// Level, loudness, load, and the picture of the sound.
#include "Rig.h"

#include "dsp/Analysis.h"
#include "ui/topbar/Loudness.h"

#include <cmath>
#include <numbers>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

// Something like music: a few tones with different places in the stereo picture, and a beat.
AudioData sound(double seconds, double rate) {
    AudioData audio = AudioData::silence(2, static_cast<std::int64_t>(seconds * rate), rate);
    for (std::size_t i = 0; i < audio.channels[0].size(); ++i) {
        const double t = static_cast<double>(i) / rate, beat = std::exp(-8.0 * std::fmod(t, 0.5));
        const auto tone = [t](double hz) { return std::sin(2.0 * std::numbers::pi * hz * t); };
        audio.channels[0][i] = static_cast<float>(0.30 * beat * tone(55.0) + 0.12 * tone(440.0) + 0.05 * tone(3100.0));
        audio.channels[1][i] = static_cast<float>(0.30 * beat * tone(55.0) + 0.06 * tone(660.0) + 0.05 * tone(5200.0));
    }
    return audio;
}

double measured(const AudioData& audio, float gain = 1.0f) {
    ShortTermLoudness loudness;
    loudness.prepare(audio.sampleRate);
    static ScopeBuffer scope;
    const int block = static_cast<int>(audio.sampleRate / 60.0);
    std::vector<float> l(static_cast<std::size_t>(block)), r(l);
    for (std::int64_t at = 0; at + block <= audio.frames(); at += block) {
        double left = 0.0, right = 0.0;
        for (int i = 0; i < block; ++i) {
            const auto n = static_cast<std::size_t>(i);
            l[n] = audio.channel(0)[at + i] * gain;
            r[n] = audio.channel(1)[at + i] * gain;
            left += static_cast<double>(l[n]) * l[n];
            right += static_cast<double>(r[n]) * r[n];
        }
        scope.writeMono(l.data(), r.data(), block);
        MeterReading level;
        level.rmsL = static_cast<float>(std::sqrt(left / block));
        level.rmsR = static_cast<float>(std::sqrt(right / block));
        loudness.update(scope, level);
    }
    return loudness.lufs().value_or(-1000.0);
}

}  // namespace

TEST_CASE("the loudness agrees with a real measurement within one unit") {
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
        const AudioData audio = sound(3.05, rate);
        dsp::AnalysisOptions options;
        options.rhythm = options.harmony = false;
        const double real = dsp::analyse(audio, options).maxShortTermLufs;
        INFO(rate << " Hz: " << real);
        CHECK(measured(audio) == Approx(real).margin(1.0));
        CHECK(measured(audio, 0.5f) == Approx(measured(audio) - 6.02).margin(0.1));
    }
    CHECK(measured(AudioData::silence(2, 48000 * 3, 48000.0)) == -1000.0);          // nothing to say about silence
}

TEST_CASE("the highest peak is kept until it is clicked, and clipping too") {
    Rig r;
    float peak = 0.5f;
    r.bar->soundSource().level = [&] { return MeterReading{peak, peak * 0.8f, peak * 0.3f, peak * 0.3f}; };
    r.frames(10);
    r.hover("master.peak");
    CHECK(r.hint().find("-6.0 dB") != std::string::npos);
    peak = 1.3f;
    r.frames(3);
    peak = 0.0f;
    r.frames(60);
    CHECK(r.hint().find("2.3 dB") != std::string::npos);
    CHECK(r.hint().find("Too loud") != std::string::npos);
    r.click("master.peak");
    r.frames(2);
    CHECK(r.hint().find("2.3") == std::string::npos);

    // Another song starts from the beginning.
    std::vector<float> loud(800);
    for (std::size_t i = 0; i < loud.size(); ++i) loud[i] = 0.9f * static_cast<float>(std::sin(0.06 * static_cast<double>(i)));
    ScopeBuffer scope;
    r.bar->soundSource().scope = &scope;
    peak = 0.9f;
    for (int i = 0; i < 60; ++i) {
        scope.write(loud.data(), static_cast<int>(loud.size()));
        r.frames(1);
    }
    r.hover("master.loudness");
    CHECK(r.hint().find("--") == std::string::npos);
    peak = 0.0f;
    REQUIRE(r.session->run("song_new", {{"discard", true}}));
    r.frames(2);
    CHECK(r.hint().find("--") != std::string::npos);
    r.hover("master.peak");
    CHECK(r.hint().find("-0.9") == std::string::npos);
}

TEST_CASE("the load, dropouts, and when nobody hears anything") {
    Rig r;
    double load = 0.12;
    int dropouts = 0;
    std::string problem;
    auto& source = r.bar->soundSource();
    source.load = [&] { return load; };
    source.dropouts = [&] { return dropouts; };
    source.problem = [&] { return problem; };
    const auto wait = [&] { for (int i = 0; i < 12; ++i) r.bar->poll(); r.frames(2); };
    wait();
    r.hover("engine.cpu");
    CHECK(r.hint().find("12%") != std::string::npos);
    dropouts = 3;
    wait();
    CHECK(r.hint().find("3") != std::string::npos);
    problem = "The sound card was unplugged.";
    wait();
    CHECK(r.hint().find("unplugged") != std::string::npos);
    problem.clear();
    wait();

    r.click("engine.cpu");
    r.frames(20);
    REQUIRE(r.shows("performance"));
    r.click("performance.reset");
    r.key("esc");
    r.settle();
    r.hover("engine.cpu");
    CHECK(r.hint().find("Dropouts") == std::string::npos);
}

TEST_CASE("wave and spectrum take turns and are remembered") {
    Rig r;
    CHECK_FALSE(r.session->settings().get("topbar.spectrum", false));
    r.click("topbar.scope");
    CHECK(r.session->settings().get("topbar.spectrum", false));
    r.settle();
    r.click("topbar.scope");
    CHECK_FALSE(r.session->settings().get("topbar.spectrum", true));
}
