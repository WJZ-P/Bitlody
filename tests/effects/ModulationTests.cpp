// Chorus, flanger, phaser, tremolo and the stereo tool.
#include "Harness.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Sync.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// Largest deviation of the frequency of a tone from its nominal value, as a ratio, from the times of its zero crossings.
double pitchDeviation(const std::vector<float>& x, double hz, std::size_t from) {
    std::vector<double> times;
    for (std::size_t i = from; i + 1 < x.size(); ++i)
        if (x[i] < 0.0f && x[i + 1] >= 0.0f) times.push_back(static_cast<double>(i) - static_cast<double>(x[i]) / (static_cast<double>(x[i + 1]) - static_cast<double>(x[i])));
    double worst = 0.0;
    for (std::size_t i = 4; i < times.size(); ++i) worst = std::max(worst, std::abs(48000.0 * 4.0 / (times[i] - times[i - 4]) / hz - 1.0));
    return worst;
}

// Dips of a response that are deeper than `depth` dB below its surroundings.
std::vector<double> notchesOf(const std::vector<float>& response, double depth) {
    std::vector<double> hz, db;
    for (double f = 30.0; f < 20000.0; f *= 1.004) {
        hz.push_back(f);
        db.push_back(responseDb(response, f, 48000));
    }
    std::vector<double> notches;
    for (std::size_t i = 1; i + 1 < db.size(); ++i)
        if (db[i] < depth && db[i] <= db[i - 1] && db[i] < db[i + 1]) notches.push_back(hz[i]);
    return notches;
}

const ParamValues kPlainChorus = {{"depth", 0}, {"spread", 0}, {"low_cut", 20}, {"high_cut", 20000}, {"mix", 100}};

}  // namespace

// ----------------------------------------------------------------------------------------- chorus
TEST_CASE("chorus: one still copy is a plain delay") {
    ParamValues values = kPlainChorus;
    values["voices"] = 1;
    values["delay"] = 10;
    Rig rig("chorus", values);
    const auto out = rig.run(impulse(4800));
    CHECK(out.l[480] == Catch::Approx(1.0).margin(1e-4));
    CHECK(peak(out.l, 0, 479) < 1.0e-4);
    CHECK(peak(out.l, 482) < 1.0e-4);
    CHECK(rig.device->visuals.values[0].load() == Catch::Approx(10.0).margin(0.01));
    CHECK(rig.device->visuals.values[1].load() == 0.0f);
}

TEST_CASE("chorus: detunes as much as it says, at any rate") {
    const auto in = stereoSine(1000, 0.5, 48000 * 6);
    for (const double rate : {0.6, 2.0, 6.0}) {
        ParamValues values = kPlainChorus;
        values["voices"] = 1;
        values["delay"] = 12;
        values["rate"] = rate;
        values["depth"] = 100;
        Rig full("chorus", values);
        values["depth"] = 50;
        Rig half("chorus", values);
        const double most = pitchDeviation(full.run(in).l, 1000, 9600);
        INFO("rate " << rate);
        CHECK(most == Catch::Approx(0.02).epsilon(0.08));               // 35 cents
        CHECK(pitchDeviation(half.run(in).l, 1000, 9600) == Catch::Approx(0.5 * most).epsilon(0.08));
    }
}

TEST_CASE("chorus: width and level") {
    const auto noise = stereoNoise(0.3, 96000);
    const Stereo mono(noise.l, noise.l);
    Rig wide("chorus"), narrow("chorus", {{"spread", 0}});
    const auto a = wide.run(mono), b = narrow.run(mono);
    CHECK(difference(a.l, a.r) > 0.05);
    CHECK(difference(b.l, b.r) == 0.0);
    for (const double voices : {1.0, 3.0, 6.0})
        for (const double mix : {25.0, 50.0, 100.0}) {
            Rig rig("chorus", {{"voices", voices}, {"mix", mix}});
            INFO("voices " << voices << " mix " << mix);
            CHECK(std::abs(toDecibel(rms(rig.run(mono).l, 9600) / rms(mono.l, 9600))) < 3.2);      // the cuts take some of the noise
        }
}

// ---------------------------------------------------------------------------------------- flanger
TEST_CASE("flanger: the notches of a comb filter") {
    Rig rig("flanger", {{"depth", 0}, {"feedback", 0}, {"delay", 1}, {"phase", 0}, {"mix", 50}});
    const auto response = rig.run(impulse(8192)).l;
    for (const double notch : {500.0, 1500.0, 2500.0}) CHECK(responseDb(response, notch, 48000) < -50.0);
    for (const double top : {1000.0, 2000.0, 5000.0}) CHECK(responseDb(response, top, 48000) == Catch::Approx(0.0).margin(0.1));
    // Feedback sharpens it; negative feedback puts peaks where the notches of the copy alone would be.
    Rig sharp("flanger", {{"depth", 0}, {"feedback", 90}, {"delay", 1}, {"mix", 100}}), inverse("flanger", {{"depth", 0}, {"feedback", -90}, {"delay", 1}, {"mix", 100}});
    const auto a = sharp.run(impulse(32768)).l, b = inverse.run(impulse(32768)).l;
    CHECK(responseDb(a, 1000, 48000) == Catch::Approx(20.0).margin(0.5));
    CHECK(responseDb(a, 1500, 48000) == Catch::Approx(-5.6).margin(0.5));
    CHECK(responseDb(b, 1500, 48000) == Catch::Approx(20.0).margin(0.5));
}

TEST_CASE("flanger: sweeps two octaves each way in time with the song") {
    Rig rig("flanger", {{"depth", 100}, {"delay", 2}, {"shape", 1}, {"phase", 180}, {"sync", fx::kFreeRateChoice.at("1/2")}});
    rig.info.playing = true;
    Stereo x(32);
    for (int block = 0; block < 3000; ++block) {
        rig.run(x.l.data(), x.r.data(), 32, 32);
        if (block < 40) continue;
        const double cycle = (rig.info.beat - 0.0085) * 0.5;        // the glide of 4 ms is a little late
        const double expected = 2.0 * static_cast<double>(lfoShape(LfoShape::triangle, cycle - std::floor(cycle)));
        CHECK(std::log2(rig.device->visuals.values[0].load() / 2.0) == Catch::Approx(expected).margin(0.05));
        CHECK(std::log2(rig.device->visuals.values[1].load() / 2.0) == Catch::Approx(-expected).margin(0.05));
    }
}

// ----------------------------------------------------------------------------------------- phaser
TEST_CASE("phaser: one notch per pair of stages") {
    const ParamValues still = {{"depth", 0}, {"feedback", 0}, {"mix", 50}, {"centre", 1000}, {"phase", 0}};
    for (int choice = 0; choice < 6; ++choice) {
        ParamValues values = still;
        values["stages"] = choice;
        Rig rig("phaser", values);
        const auto notches = notchesOf(rig.run(impulse(16384)).l, -25.0);
        INFO(2 * (choice + 1) << " stages");
        REQUIRE(notches.size() == static_cast<std::size_t>(choice + 1));
        if (choice == 0) CHECK(notches[0] == Catch::Approx(1000.0).epsilon(0.01));
        if (choice == 2) CHECK(notches[1] == Catch::Approx(1000.0).epsilon(0.01));        // the middle one stays
    }
    // An all-pass chain alone changes no level.
    Rig wet("phaser", {{"depth", 0}, {"feedback", 0}, {"mix", 100}});
    const auto response = wet.run(impulse(16384)).l;
    for (const double hz : {50.0, 700.0, 3000.0, 15000.0}) CHECK(responseDb(response, hz, 48000) == Catch::Approx(0.0).margin(0.02));
}

TEST_CASE("phaser: feedback sings but stays finite") {
    for (const double feedback : {-95.0, 95.0}) {
        Rig rig("phaser", {{"feedback", feedback}, {"mix", 50}, {"depth", 100}, {"stages", 5}});
        const auto out = rig.run(stereoNoise(1.0, 192000));
        INFO("feedback " << feedback);
        CHECK(peak(out.l) < 4.0);
        CHECK(peak(rig.run(Stereo(96000)).l, 72000) < 1.0e-4);
    }
}

// ---------------------------------------------------------------------------------------- tremolo
TEST_CASE("tremolo: the volume follows the shape") {
    const Stereo ones(std::vector<float>(96000, 1.0f), std::vector<float>(96000, 1.0f));
    for (int shape = 0; shape < 4; ++shape)
        for (const double width : {50.0, 80.0}) {
            Rig rig("tremolo", {{"sync", fx::kFreeRateChoice.at("1/4")}, {"depth", 60}, {"shape", shape}, {"width", width}, {"smooth", 0.5}});
            rig.info.playing = true;
            const auto out = rig.run(ones);
            INFO("shape " << shape << " width " << width);
            for (std::size_t i = 5000; i < 96000; i += 997) {
                const double phase = static_cast<double>(i % 24000) / 24000.0;
                if (std::abs(phase - 0.01 * width) < 0.01 || phase < 0.01) continue;        // the jumps are rounded off
                CHECK(out.l[i] == Catch::Approx(1.0 - 0.6 * (1.0 - static_cast<double>(tremoloGain(static_cast<LfoShape>(shape), 0.01 * width, phase)))).margin(0.004));
            }
            CHECK(peak(out.l) <= 1.0);
            CHECK(difference(out.l, out.r) == 0.0);
        }
}

TEST_CASE("tremolo: auto-pan moves the sound from side to side") {
    const Stereo ones(std::vector<float>(96000, 1.0f), std::vector<float>(96000, 1.0f));
    Rig rig("tremolo", {{"rate", 2}, {"depth", 100}, {"phase", 180}, {"smooth", 0.5}});
    const auto out = rig.run(ones);
    double widest = 0.0;
    for (std::size_t i = 1000; i < 96000; i += 101) {
        CHECK(out.l[i] + out.r[i] == Catch::Approx(1.0).margin(1.0e-3));
        widest = std::max(widest, static_cast<double>(std::abs(out.l[i] - out.r[i])));
    }
    CHECK(widest > 0.99);
}

// ----------------------------------------------------------------------------------------- stereo
TEST_CASE("stereo: gain, pan laws and width") {
    const Stereo in(std::vector<float>(4800, 0.5f), std::vector<float>(4800, 0.3f));
    const auto through = [&](const ParamValues& values) {
        Rig rig("stereo", values);
        const auto out = rig.run(in);
        return std::pair{static_cast<double>(out.l.back()), static_cast<double>(out.r.back())};
    };
    const double root2 = std::numbers::sqrt2;
    CHECK(through({{"gain", 6}}).first == Catch::Approx(0.5 * std::pow(10.0, 0.3)));
    CHECK(through({{"gain", -60}}) == std::pair{0.0, 0.0});
    for (const double law : {0.0, 1.0, 2.0, 3.0}) CHECK(through({{"pan_law", law}}) == std::pair{0.5, static_cast<double>(0.3f)});       // the centre changes nothing
    const std::vector<double> side = {1.0, root2, std::sqrt(2.0 * root2), 2.0};
    for (std::size_t law = 0; law < side.size(); ++law) {
        INFO("pan law " << law);
        const auto left = through({{"pan_law", static_cast<double>(law)}, {"pan", -100}}), right = through({{"pan_law", static_cast<double>(law)}, {"pan", 100}});
        CHECK(left.first == Catch::Approx(0.5 * side[law]).epsilon(1e-4));
        CHECK(std::abs(left.second) < 1.0e-6);
        CHECK(std::abs(right.first) < 1.0e-6);
        CHECK(right.second == Catch::Approx(0.3 * side[law]).epsilon(1e-4));
    }
    CHECK(through({{"width", 0}}).first == Catch::Approx(0.4));
    CHECK(through({{"width", 0}}).second == Catch::Approx(0.4));
    CHECK(through({{"width", 200}}).first == Catch::Approx(0.6));
    CHECK(through({{"width", 200}}).second == Catch::Approx(0.2));
    CHECK(through({{"swap", 1}}) == std::pair{static_cast<double>(0.3f), 0.5});
    CHECK(through({{"flip_left", 1}}) == std::pair{-0.5, static_cast<double>(0.3f)});
    CHECK(through({{"flip_right", 1}}) == std::pair{0.5, static_cast<double>(-0.3f)});
}

TEST_CASE("stereo: mono bass, constant offsets and meters") {
    const std::vector<float> none(96000, 0.0f);
    const auto sideLeft = [&](double hz, double below) {
        Rig rig("stereo", {{"mono_below", below}});
        const auto out = rig.run({sine(hz, 0.5, 96000), none});     // only on the left: half of it is a difference between the channels
        std::vector<float> side(out.size());
        for (std::size_t i = 0; i < side.size(); ++i) side[i] = 0.5f * (out.l[i] - out.r[i]);
        return toDecibel(std::abs(tone(side, hz, 48000, 48000)) / 0.25);
    };
    CHECK(sideLeft(40, 200) < -40.0);
    CHECK(sideLeft(2000, 200) == Catch::Approx(0.0).margin(0.05));
    CHECK(sideLeft(40, 20) == Catch::Approx(0.0).margin(1e-6));
    Rig centred("stereo", {{"mono_below", 300}});
    const auto bass = stereoSine(50, 0.5, 48000);
    CHECK(difference(centred.run(bass).l, bass.l) == 0.0);          // what is in the middle is not touched

    Rig dc("stereo", {{"dc_filter", 1}});
    auto offset = stereoSine(100, 0.3, 96000);
    for (auto& v : offset.l) v += 0.4f;
    const auto repaired = dc.run(offset);
    double mean = 0.0;
    for (std::size_t i = 48000; i < 96000; ++i) mean += static_cast<double>(repaired.l[i]) / 48000.0;
    CHECK(std::abs(mean) < 0.002);
    CHECK(rms(repaired.l, 48000) == Catch::Approx(0.3 / std::numbers::sqrt2).epsilon(0.02));

    const auto meters = [](const Stereo& in) {
        Rig rig("stereo");
        rig.run(in);
        return std::pair{static_cast<double>(rig.device->visuals.values[0].load()), static_cast<double>(rig.device->visuals.values[1].load())};
    };
    const auto a = noise(0.5, 96000, 1), b = noise(0.5, 96000, 2);
    auto minus = a;
    for (auto& v : minus) v = -v;
    CHECK(meters({a, a}).first == Catch::Approx(1.0).margin(0.001));
    CHECK(meters({a, minus}).first == Catch::Approx(-1.0).margin(0.001));
    CHECK(std::abs(meters({a, b}).first) < 0.1);
    CHECK(meters({a, a}).second == Catch::Approx(0.0).margin(0.001));
    CHECK(meters({a, none}).second == Catch::Approx(-1.0).margin(0.001));
    CHECK(meters({none, a}).second == Catch::Approx(1.0).margin(0.001));
}
