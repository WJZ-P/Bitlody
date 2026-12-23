// The live loudness meter against the standard and against the offline measurement of the exporter.
#include "core/Types.h"
#include "dsp/Analysis.h"
#include "dsp/AudioData.h"
#include "ui/mixer/Loudness.h"

#include <catch_amalgamated.hpp>

#include <cmath>
#include <numbers>
#include <random>
#include <vector>

using namespace bitlody;
using bitlody::ui::mixer::LiveLoudness;
using Catch::Approx;

namespace {

std::vector<float> sine(double seconds, double hz, double peakDb, double rate) {
    std::vector<float> out(static_cast<std::size_t>(seconds * rate));
    const double gain = dbToGain(peakDb);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<float>(gain * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
    return out;
}

// In pieces of odd lengths, as frames of the interface deliver them.
void feed(LiveLoudness& meter, const std::vector<float>& samples, double width = 1.0) {
    std::size_t at = 0;
    for (int n = 733; at < samples.size(); n = 700 + (n * 7) % 200) {
        const auto count = std::min<std::size_t>(static_cast<std::size_t>(n), samples.size() - at);
        meter.add(samples.data() + at, static_cast<int>(count), width);
        at += count;
    }
}

}  // namespace

TEST_CASE("a sine of 1 kHz in both channels is as loud as its peak level") {
    // BS.1770: 0 dBFS in one channel gives -3.01 LKFS, so the same in both gives 0.
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
        INFO(rate);
        LiveLoudness meter;
        meter.setSampleRate(rate);
        CHECK(meter.shortTerm() == kSilenceDb);
        CHECK(meter.integrated() == kSilenceDb);
        feed(meter, sine(5.0, 997.0, -20.0, rate));
        CHECK(meter.shortTerm() == Approx(-20.0).margin(0.1));
        CHECK(meter.integrated() == Approx(-20.0).margin(0.1));
        meter.reset();
        CHECK(meter.integrated() == kSilenceDb);
    }
}

TEST_CASE("channels that have nothing in common are louder than their mean says") {
    LiveLoudness meter;
    meter.setSampleRate(48000.0);
    feed(meter, sine(4.0, 997.0, -20.0, 48000.0), 2.0);
    CHECK(meter.shortTerm() == Approx(-17.0).margin(0.1));
}

TEST_CASE("pauses and quiet passages do not lower the integrated loudness") {
    LiveLoudness meter;
    meter.setSampleRate(48000.0);
    feed(meter, sine(6.0, 997.0, -18.0, 48000.0));
    feed(meter, std::vector<float>(48000 * 6, 0.0f));               // a pause: the first gate
    CHECK(meter.shortTerm() == kSilenceDb);
    CHECK(meter.integrated() == Approx(-18.0).margin(0.2));
    feed(meter, sine(6.0, 997.0, -45.0, 48000.0));                  // far below the rest: the second gate
    CHECK(meter.integrated() == Approx(-18.0).margin(0.2));
}

TEST_CASE("it agrees with the measurement of a finished file") {
    // Noise with a tilt and a slow swell, the same in both channels.
    std::mt19937 noise(7);
    std::vector<float> samples(48000 * 12);
    double low = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double white = static_cast<double>(noise()) / 4294967295.0 * 2.0 - 1.0;
        low += 0.12 * (white - low);
        samples[i] = static_cast<float>((0.3 * low + 0.05 * white) * (0.6 + 0.4 * std::sin(static_cast<double>(i) / 24000.0)));
    }
    LiveLoudness meter;
    meter.setSampleRate(48000.0);
    feed(meter, samples);
    AudioData file;
    file.sampleRate = 48000.0;
    file.channels = {samples, samples};
    dsp::AnalysisOptions options;
    options.rhythm = options.harmony = false;
    const auto report = dsp::analyse(file, options);
    CHECK(meter.integrated() == Approx(report.integratedLufs).margin(0.2));
}

TEST_CASE("broken samples do not break the meter") {
    LiveLoudness meter;
    meter.setSampleRate(48000.0);
    std::vector<float> bad(4800, std::nanf(""));
    meter.add(bad.data(), 4800, 1.0);
    feed(meter, sine(4.0, 997.0, -20.0, 48000.0));
    CHECK(meter.shortTerm() == Approx(-20.0).margin(0.2));
}
