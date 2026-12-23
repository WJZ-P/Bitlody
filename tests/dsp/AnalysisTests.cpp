#include "core/Music.h"
#include "dsp/Analysis.h"
#include "dsp/Oscillator.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;

namespace {

constexpr double kTau = 2.0 * std::numbers::pi;

AudioData blank(double seconds, double sampleRate = 48000.0, int channels = 2) {
    return AudioData::silence(channels, std::llround(seconds * sampleRate), sampleRate);
}

std::size_t frameAt(const AudioData& a, double seconds) { return static_cast<std::size_t>(std::llround(seconds * a.sampleRate)); }

// Adds a sine to all channels between two times, optionally with a short fade at both ends.
void addSine(AudioData& a, double hz, double db, double from = 0.0, double to = 1.0e9, double degrees = 0.0, double fade = 0.0) {
    const double gain = std::pow(10.0, db / 20.0);
    for (auto& c : a.channels) {
        const std::size_t first = frameAt(a, from), last = to > a.seconds() ? c.size() : frameAt(a, to);
        for (std::size_t i = first; i < last; ++i) {
            const double t = static_cast<double>(i) / a.sampleRate, inside = std::min(t - from, static_cast<double>(last - i) / a.sampleRate);
            const double envelope = fade > 0.0 ? std::clamp(inside / fade, 0.0, 1.0) : 1.0;
            c[i] += static_cast<float>(gain * envelope * std::sin(kTau * hz * t + degrees * kTau / 360.0));
        }
    }
}

void addNoise(AudioData& a, float gain, std::uint32_t seed = 1) {
    dsp::Random random(seed);
    for (auto& c : a.channels)
        for (auto& v : c) v += gain * random.bipolar();
}

// A short decaying burst: `hz` 0 = noise (hat, snare), otherwise a pitched hit (kick, click).
void addHit(AudioData& a, double time, float gain, double hz, double decay, dsp::Random& random) {
    const std::size_t first = frameAt(a, time);
    float previous = 0.0f;
    for (std::size_t i = 0; i < frameAt(a, decay * 8.0) && first + i < a.channels[0].size(); ++i) {
        const double t = static_cast<double>(i) / a.sampleRate;
        const float noise = random.bipolar();
        const float v = gain * static_cast<float>(std::exp(-t / decay)) * (hz > 0.0 ? static_cast<float>(std::sin(kTau * hz * t)) : 0.7f * (noise - previous));
        previous = noise;
        for (auto& c : a.channels) c[first + i] += v;
    }
}

// One bar of drums per string of 16 steps: k kick, s snare, h hat, H loud hat; capital letters of k and s add a hat.
AudioData drumLoop(const std::string& steps, double bpm, int repeats) {
    const double step = 15.0 / bpm;
    AudioData a = blank(static_cast<double>(steps.size()) * repeats * step);
    dsp::Random random(11);
    for (std::size_t i = 0; i < steps.size() * static_cast<std::size_t>(repeats); ++i) {
        const char c = steps[i % steps.size()];
        const double time = static_cast<double>(i) * step;
        if (c == 'k' || c == 'K') {
            addHit(a, time, 0.7f, 70.0, 0.08, random);
            addHit(a, time, 0.3f, 1500.0, 0.003, random);
        }
        if (c == 's' || c == 'S') addHit(a, time, 0.6f, 0.0, 0.05, random);
        if (c == 'h' || c == 'H' || c == 'K' || c == 'S') addHit(a, time, c == 'H' ? 0.3f : 0.15f, 0.0, 0.015, random);
    }
    return a;
}

void addTone(AudioData& a, double time, double length, double pitch, float gain, bool saw) {
    dsp::Oscillator oscillator;
    const double dt = dsp::pitchToHz(pitch) / a.sampleRate;
    const std::size_t first = frameAt(a, time), count = frameAt(a, length);
    for (std::size_t i = 0; i < count && first + i < a.channels[0].size(); ++i) {
        const double edge = std::min(static_cast<double>(i), static_cast<double>(count - i)) / (0.01 * a.sampleRate);
        const auto v = static_cast<float>(gain * std::min(1.0, edge) * (saw ? oscillator.saw(dt) : oscillator.sine()));
        oscillator.advance(dt);
        for (auto& c : a.channels) c[first + i] += v;
    }
}

// Block chords with a bass note, one second each, moved up by `shift` semitones.
AudioData chordSong(std::initializer_list<const char*> chords, int shift, bool saw) {
    AudioData a = blank(static_cast<double>(chords.size()));
    double time = 0.0;
    for (const char* name : chords) {
        const auto chord = parseChord(name);
        REQUIRE(chord);
        const int root = (chord->root + shift) % 12;
        addTone(a, time, 1.0, 36 + root, 0.2f, saw);
        for (const int interval : chord->intervals) addTone(a, time, 1.0, 48 + (root + interval) % 12, 0.1f, saw);
        time += 1.0;
    }
    return a;
}

const dsp::AnalysisOptions kLevelsOnly{.loudnessInterval = 1.0, .silenceDb = -60.0, .minGapSeconds = 0.5, .rhythm = false, .harmony = false};
const dsp::AnalysisOptions kRhythmOnly{.loudnessInterval = 0.0, .silenceDb = -60.0, .minGapSeconds = 0.5, .rhythm = true, .harmony = false};
const dsp::AnalysisOptions kHarmonyOnly{.loudnessInterval = 0.0, .silenceDb = -60.0, .minGapSeconds = 0.5, .rhythm = false, .harmony = true};

// Sine at 1 kHz whose level changes: pairs of dBFS and seconds.
dsp::AudioReport steps(std::initializer_list<std::pair<double, double>> parts) {
    double total = 0.0;
    for (const auto& [db, length] : parts) total += length;
    AudioData a = blank(total);
    double time = 0.0;
    for (const auto& [db, length] : parts) {
        addSine(a, 1000.0, db, time, time + length);
        time += length;
    }
    return dsp::analyse(a, kLevelsOnly);
}

double bandOf(const dsp::AudioReport& r, const std::string& id) {
    for (std::size_t i = 0; i < dsp::kNumBands; ++i)
        if (id == dsp::kFrequencyBands[i].id) return r.bandDb[i];
    FAIL("no band " << id);
    return 0.0;
}

}  // namespace

// ------------------------------------------------------------------------------------ loudness
TEST_CASE("loudness follows the reference of BS.1770 at every sample rate") {
    for (const double sampleRate : {44100.0, 48000.0, 96000.0, 192000.0}) {
        AudioData a = blank(5.0, sampleRate);
        addSine(a, 997.0, -23.0);
        const auto r = dsp::analyse(a, kLevelsOnly);
        INFO("sample rate " << sampleRate);
        CHECK(r.integratedLufs == Catch::Approx(-23.0).margin(0.05));
        CHECK(r.maxMomentaryLufs == Catch::Approx(-23.0).margin(0.05));
        CHECK(r.maxShortTermLufs == Catch::Approx(-23.0).margin(0.05));
        CHECK(r.loudnessRange == Catch::Approx(0.0).margin(0.05));
        CHECK(r.samplePeakDb == Catch::Approx(-23.0).margin(0.01));
        CHECK(r.rmsDb == Catch::Approx(-26.01).margin(0.01));
        CHECK(r.crestDb == Catch::Approx(3.01).margin(0.01));
    }
    AudioData mono = blank(5.0, 48000.0, 1);
    addSine(mono, 997.0, 0.0);
    CHECK(dsp::analyse(mono, kLevelsOnly).integratedLufs == Catch::Approx(-3.01).margin(0.03));
}

TEST_CASE("the gate ignores pauses and quiet passages (EBU Tech 3341, cases 3 to 5)") {
    CHECK(steps({{-36, 10}, {-23, 60}, {-36, 10}}).integratedLufs == Catch::Approx(-23.0).margin(0.1));
    CHECK(steps({{-72, 10}, {-36, 10}, {-23, 60}, {-36, 10}, {-72, 10}}).integratedLufs == Catch::Approx(-23.0).margin(0.1));
    CHECK(steps({{-26, 20}, {-20, 20.1}, {-26, 20}}).integratedLufs == Catch::Approx(-23.0).margin(0.1));
}

TEST_CASE("loudness range (EBU Tech 3342, cases 1 to 4)") {
    CHECK(steps({{-20, 20}, {-30, 20}}).loudnessRange == Catch::Approx(10.0).margin(0.2));
    CHECK(steps({{-20, 20}, {-15, 20}}).loudnessRange == Catch::Approx(5.0).margin(0.2));
    CHECK(steps({{-40, 20}, {-20, 20}}).loudnessRange == Catch::Approx(20.0).margin(0.2));
    CHECK(steps({{-50, 20}, {-35, 20}, {-20, 20}, {-35, 20}, {-50, 20}}).loudnessRange == Catch::Approx(15.0).margin(0.2));
}

TEST_CASE("loudness over time has one value per interval") {
    AudioData a = blank(4.02);
    addSine(a, 1000.0, -20.0, 0.0, 2.0);
    addSine(a, 1000.0, -30.0, 2.0, 4.02);
    auto options = kLevelsOnly;
    options.loudnessInterval = 0.5;
    const auto r = dsp::analyse(a, options);
    REQUIRE(r.loudnessOverTime.size() == 8);        // the last 20 ms are too short to say anything
    for (std::size_t i = 0; i < 4; ++i) CHECK(r.loudnessOverTime[i] == Catch::Approx(-20.0).margin(0.1));
    for (std::size_t i = 5; i < 8; ++i) CHECK(r.loudnessOverTime[i] == Catch::Approx(-30.0).margin(0.1));

    // An interval that is no whole number of samples or tenths of a second: a bar at 131 bpm.
    options.loudnessInterval = 240.0 / 131.0;
    CHECK(dsp::analyse(a, options).loudnessOverTime.size() == 3);
    options.loudnessInterval = 0.0;
    CHECK(dsp::analyse(a, options).loudnessOverTime.empty());
}

TEST_CASE("a hit shorter than the measuring window still has a loudness") {
    AudioData a = blank(0.1);
    addSine(a, 1000.0, -10.0);
    const auto r = dsp::analyse(a);
    CHECK(r.integratedLufs == Catch::Approx(-10.0).margin(0.3));
    CHECK(r.maxMomentaryLufs == r.integratedLufs);
    CHECK(r.loudnessRange == 0.0);
}

// -------------------------------------------------------------------------------------- levels
TEST_CASE("true peak finds what lies between the samples") {
    // At a quarter of the sample rate and 45 degrees every sample misses the crest by 3 dB.
    AudioData a = blank(1.0);
    addSine(a, 12000.0, -6.02, 0.0, 1.0e9, 45.0, 0.05);
    const auto r = dsp::analyse(a, kLevelsOnly);
    CHECK(r.samplePeakDb == Catch::Approx(-9.03).margin(0.02));
    CHECK(r.truePeakDb == Catch::Approx(-6.02).margin(0.1));

    AudioData third = blank(1.0);
    addSine(third, 8000.0, -6.02, 0.0, 1.0e9, 60.0, 0.05);
    CHECK(dsp::analyse(third, kLevelsOnly).truePeakDb == Catch::Approx(-6.02).margin(0.2));

    AudioData over = blank(1.0);
    addSine(over, 12000.0, 3.0, 0.0, 1.0e9, 45.0, 0.05);
    const auto loud = dsp::analyse(over, kLevelsOnly);
    CHECK(loud.samplePeakDb < 0.01);
    CHECK(loud.clippedSamples == 0);
    CHECK(loud.truePeakDb == Catch::Approx(3.0).margin(0.1));
}

TEST_CASE("true peak is never below the sample peak and barely above it for slow signals") {
    AudioData noise = blank(1.0);
    addNoise(noise, 0.5f);
    const auto r = dsp::analyse(noise, kLevelsOnly);
    CHECK(r.truePeakDb >= r.samplePeakDb);

    AudioData low = blank(1.0);
    addSine(low, 100.0, -12.0, 0.0, 1.0e9, 0.0, 0.1);
    const auto s = dsp::analyse(low, kLevelsOnly);
    CHECK(s.truePeakDb == Catch::Approx(s.samplePeakDb).margin(0.01));
}

TEST_CASE("clipped samples are counted, full scale peaks are not") {
    AudioData a = blank(1.0, 48000.0, 1);
    addSine(a, 440.0, 0.0);
    CHECK(dsp::analyse(a, kLevelsOnly).clippedSamples == 0);

    AudioData hot = blank(1.0, 48000.0, 1);
    addSine(hot, 440.0, 6.0);
    const auto beyond = std::count_if(hot.channels[0].begin(), hot.channels[0].end(), [](float v) { return std::abs(v) > 1.0f; });
    REQUIRE(beyond > 1000);
    CHECK(dsp::analyse(hot, kLevelsOnly).clippedSamples == beyond);

    // The same signal after a converter cut it off: flat tops at full scale.
    for (auto& v : hot.channels[0]) v = std::clamp(v, -1.0f, 1.0f);
    const auto flat = dsp::analyse(hot, kLevelsOnly);
    CHECK(flat.samplePeakDb == Catch::Approx(0.0).margin(1.0e-6));
    CHECK(flat.clippedSamples == Catch::Approx(static_cast<double>(beyond)).epsilon(0.02));
}

TEST_CASE("DC offset is reported for the worst channel and does not count as sub bass") {
    AudioData a = blank(1.0);
    addSine(a, 1000.0, -20.0);
    for (auto& v : a.channels[1]) v -= 0.1f;
    const auto r = dsp::analyse(a, kLevelsOnly);
    CHECK(r.dcOffset == Catch::Approx(-0.1).margin(0.001));

    AudioData steady = blank(10.0);
    addSine(steady, 1000.0, -20.0);
    for (auto& c : steady.channels)
        for (auto& v : c) v += 0.05f;
    CHECK(bandOf(dsp::analyse(steady, kLevelsOnly), "sub") < -25.0);
}

TEST_CASE("stereo image") {
    AudioData mono = blank(1.0);
    addNoise(mono, 0.3f);
    mono.channels[1] = mono.channels[0];
    auto r = dsp::analyse(mono, kLevelsOnly);
    CHECK(r.correlation == Catch::Approx(1.0));
    CHECK(r.width == Catch::Approx(0.0).margin(1.0e-9));
    CHECK(r.balanceDb == Catch::Approx(0.0).margin(1.0e-9));

    for (auto& v : mono.channels[1]) v = -v;
    r = dsp::analyse(mono, kLevelsOnly);
    CHECK(r.correlation == Catch::Approx(-1.0));
    CHECK(r.width == Catch::Approx(1.0));

    AudioData wide = blank(1.0);
    addNoise(wide, 0.3f);
    r = dsp::analyse(wide, kLevelsOnly);
    CHECK(r.correlation == Catch::Approx(0.0).margin(0.02));
    CHECK(r.width == Catch::Approx(0.5).margin(0.01));

    for (auto& v : wide.channels[1]) v *= 0.5f;
    CHECK(dsp::analyse(wide, kLevelsOnly).balanceDb == Catch::Approx(-6.02).margin(0.1));
    std::fill(wide.channels[1].begin(), wide.channels[1].end(), 0.0f);
    r = dsp::analyse(wide, kLevelsOnly);
    CHECK(r.correlation == 0.0);
    CHECK(r.width == Catch::Approx(0.5));
    CHECK(r.balanceDb < -60.0);

    const AudioData single = blank(1.0, 48000.0, 1);
    CHECK(dsp::analyse(single, kLevelsOnly).correlation == 1.0);
}

// ---------------------------------------------------------------------------------------- tone
TEST_CASE("each frequency lands in its band") {
    const std::pair<double, const char*> tones[] = {{45, "sub"}, {120, "bass"}, {350, "low_mid"}, {1000, "mid"}, {3500, "high_mid"}, {9000, "high"}, {15000, "air"}};
    for (const auto& [hz, band] : tones) {
        AudioData a = blank(1.0);
        addSine(a, hz, -12.0, 0.0, 1.0e9, 0.0, 0.05);
        const auto r = dsp::analyse(a, kLevelsOnly);
        INFO(hz << " Hz");
        for (std::size_t b = 0; b < dsp::kNumBands; ++b) {
            if (std::string(dsp::kFrequencyBands[b].id) == band) CHECK(r.bandDb[b] == Catch::Approx(0.0).margin(0.1));
            else CHECK(r.bandDb[b] < -25.0);
        }
        CHECK(r.centroidHz == Catch::Approx(hz).epsilon(0.15));
    }
}

TEST_CASE("the tilt of the spectrum: white, pink and brown noise") {
    AudioData white = blank(5.0), pink = blank(5.0), brown = blank(5.0);
    addNoise(white, 0.2f);
    dsp::Random random(5);
    for (std::size_t c = 0; c < 2; ++c) {
        double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0, level = 0;
        for (std::size_t i = 0; i < pink.channels[c].size(); ++i) {
            const double w = random.bipolar();
            b0 = 0.99886 * b0 + w * 0.0555179; b1 = 0.99332 * b1 + w * 0.0750759; b2 = 0.96900 * b2 + w * 0.1538520;   // Paul Kellet's filter
            b3 = 0.86650 * b3 + w * 0.3104856; b4 = 0.55000 * b4 + w * 0.5329522; b5 = -0.7616 * b5 - w * 0.0168980;
            pink.channels[c][i] = static_cast<float>(0.05 * (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362));
            b6 = w * 0.115926;
            level = 0.9995 * level + 0.02 * w;
            brown.channels[c][i] = static_cast<float>(level);
        }
    }
    CHECK(dsp::analyse(white, kLevelsOnly).slopeDbPerOctave == Catch::Approx(0.0).margin(0.15));
    CHECK(dsp::analyse(pink, kLevelsOnly).slopeDbPerOctave == Catch::Approx(-3.0).margin(0.15));
    CHECK(dsp::analyse(brown, kLevelsOnly).slopeDbPerOctave == Catch::Approx(-6.0).margin(0.3));

    const auto r = dsp::analyse(white, kLevelsOnly);
    CHECK(bandOf(r, "air") == Catch::Approx(-3.0).margin(0.1));     // half of the bandwidth
    CHECK(bandOf(r, "high") == Catch::Approx(-6.0).margin(0.1));    // a quarter
    CHECK(bandOf(r, "mid") == Catch::Approx(10.0 * std::log10(1500.0 / 24000.0)).margin(0.2));
}

// ------------------------------------------------------------------------------------- silence
TEST_CASE("silence at the ends and in between is measured to the sample") {
    AudioData a = blank(5.0);
    const auto on = [&](double from, double to) {
        for (auto& c : a.channels)
            for (std::size_t i = frameAt(a, from); i < frameAt(a, to); ++i) c[i] = 0.5f;
    };
    on(0.5, 1.0);
    on(1.25, 2.0);
    on(3.0, 4.75);
    const auto r = dsp::analyse(a, kLevelsOnly);
    CHECK(r.leadingSilence == Catch::Approx(0.5));
    CHECK(r.trailingSilence == Catch::Approx(0.25));
    REQUIRE(r.gaps.size() == 1);                    // the pause of 0.25 s is shorter than minGapSeconds
    CHECK(r.gaps[0].start == Catch::Approx(2.0));
    CHECK(r.gaps[0].end == Catch::Approx(3.0));
    auto options = kLevelsOnly;
    options.minGapSeconds = 0.2;
    CHECK(dsp::analyse(a, options).gaps.size() == 2);
}

// ----------------------------------------------------------------------------------- edge cases
TEST_CASE("empty, silent, tiny and broken audio") {
    const auto nothing = dsp::analyse(AudioData{});
    CHECK(nothing.seconds == 0.0);
    CHECK(nothing.integratedLufs == kSilenceDb);
    CHECK(nothing.bandDb[0] == kSilenceDb);

    const auto silent = dsp::analyse(blank(3.0));
    CHECK(silent.seconds == Catch::Approx(3.0));
    CHECK(silent.integratedLufs == kSilenceDb);
    CHECK(silent.truePeakDb == kSilenceDb);
    CHECK(silent.leadingSilence == Catch::Approx(3.0));
    CHECK(silent.trailingSilence == 0.0);
    CHECK(silent.onsets.empty());
    CHECK(silent.bpm == 0.0);
    CHECK(silent.keyConfidence == 0.0);
    CHECK(silent.centroidHz == 0.0);

    AudioData one = blank(1.0 / 48000.0);
    one.channels[0][0] = 0.5f;
    CHECK(dsp::analyse(one).samplePeakDb == Catch::Approx(-6.02).margin(0.01));

    AudioData broken = blank(1.0);
    addSine(broken, 1000.0, -20.0);
    broken.channels[0][100] = std::numeric_limits<float>::quiet_NaN();
    broken.channels[1][200] = std::numeric_limits<float>::infinity();
    broken.channels[1][300] = -1.0e30f;
    const auto r = dsp::analyse(broken);
    CHECK(r.invalidSamples == 3);
    CHECK(r.samplePeakDb == Catch::Approx(-20.0).margin(0.01));
    CHECK(std::isfinite(r.integratedLufs));
    CHECK(std::isfinite(r.centroidHz));

    AudioData odd = blank(1.0);
    odd.sampleRate = 0.0;
    CHECK(dsp::analyse(odd).seconds == 0.0);
}

TEST_CASE("unusual sample rates work") {
    for (const double sampleRate : {8000.0, 22050.0, 192000.0}) {
        AudioData a = blank(4.0, sampleRate);           // two bars at 120 BPM
        dsp::Random random(2);
        for (int i = 0; i < 16; ++i) addHit(a, 0.25 * i, 0.5f, 1000.0, 0.02, random);
        const auto r = dsp::analyse(a);
        INFO("sample rate " << sampleRate);
        CHECK(std::isfinite(r.integratedLufs));
        CHECK(r.onsets.size() == 16);
        CHECK(r.bpm == Catch::Approx(120.0).margin(0.1));
    }
}

TEST_CASE("the same audio gives the same report") {
    const AudioData a = drumLoop("KhhhShhhKhkhShhh", 112.0, 2);
    const auto first = dsp::analyse(a), second = dsp::analyse(a);
    CHECK(first.integratedLufs == second.integratedLufs);
    CHECK(first.truePeakDb == second.truePeakDb);
    CHECK(first.onsets == second.onsets);
    CHECK(first.bpm == second.bpm);
    CHECK(first.chroma == second.chroma);
    CHECK(first.bandDb == second.bandDb);
}

// -------------------------------------------------------------------------------------- rhythm
TEST_CASE("onsets are found within two milliseconds") {
    AudioData a = blank(4.0);
    dsp::Random random(3);
    const std::vector<double> times{0.1, 0.35, 0.47, 0.9, 1.333, 1.5, 2.02, 2.1, 2.75, 3.4};
    for (const double t : times) addHit(a, t, 0.4f, random.unit() < 0.5f ? 0.0 : 800.0, 0.02, random);
    const auto r = dsp::analyse(a, kRhythmOnly);
    REQUIRE(r.onsets.size() == times.size());
    for (std::size_t i = 0; i < times.size(); ++i) CHECK(r.onsets[i] == Catch::Approx(times[i]).margin(0.002));
    CHECK(r.onsetsPerSecond == Catch::Approx(2.5));
}

TEST_CASE("each note of a melody is an onset, sustained sounds have only one") {
    for (const bool saw : {false, true}) {
        AudioData melody = blank(4.0);
        const std::vector<int> notes = saw ? std::vector<int>{60, 62, 64, 65, 67, 65, 64, 62} : std::vector<int>{60, 64, 67, 72, 76, 72, 67, 64};
        for (int i = 0; i < 16; ++i) addTone(melody, 0.25 * i, 0.25, notes[static_cast<std::size_t>(i % 8)], 0.3f, saw);
        const auto r = dsp::analyse(melody, kRhythmOnly);
        REQUIRE(r.onsets.size() == 16);
        for (std::size_t i = 0; i < 16; ++i) CHECK(r.onsets[i] == Catch::Approx(0.25 * static_cast<double>(i)).margin(0.012));
    }

    AudioData noise = blank(4.0);
    addNoise(noise, 0.3f);
    CHECK(dsp::analyse(noise, kRhythmOnly).onsets.size() == 1);

    AudioData bass = blank(4.0);                    // the pulses of a low saw are not hits
    addTone(bass, 0.0, 4.0, 33, 0.4f, true);
    CHECK(dsp::analyse(bass, kRhythmOnly).onsets.size() == 1);
    CHECK(dsp::analyse(bass, kRhythmOnly).bpm == 0.0);
}

TEST_CASE("tempo of click tracks") {
    for (const double bpm : {30.0, 47.5, 60.0, 72.0, 90.0, 100.0, 118.3, 120.0, 128.0, 140.0, 150.0}) {
        AudioData a = blank(16.0);
        dsp::Random random(4);
        for (double t = 0.1; t < 15.9; t += 60.0 / bpm) addHit(a, t, 0.7f, 2000.0, 0.004, random);
        const auto r = dsp::analyse(a, kRhythmOnly);
        INFO("clicks at " << bpm);
        CHECK(r.bpm == Catch::Approx(bpm).epsilon(0.0005));
        CHECK(r.bpmConfidence > 0.9);
    }
    // Nothing tells 240 clicks a minute from 120 beats with a note in between.
    AudioData fast = blank(16.0);
    dsp::Random random(4);
    for (double t = 0.0; t < 15.9; t += 0.25) addHit(fast, t, 0.7f, 2000.0, 0.004, random);
    CHECK(dsp::analyse(fast, kRhythmOnly).bpm == Catch::Approx(120.0).epsilon(0.0005));
}

TEST_CASE("tempo of drum loops") {
    struct Loop { const char* name; const char* steps; double bpm; };
    const Loop loops[] = {
        {"house", "K-H-S-H-K-H-S-H-", 124.0}, {"boom bap", "K-h-S-hkh-K-S-h-", 92.0}, {"slow", "K-h-S-h-K-h-S-h-", 74.0},
        {"trap", "K-h-h-h-S-h-hhk-K-h-h-h-S-k-hhh-", 144.0}, {"drum and bass", "K-h-S-h-h-K-S-h-", 172.0}, {"rock", "K-h-S-h-K-K-S-h-", 118.0}};
    for (const auto& loop : loops) {
        const auto r = dsp::analyse(drumLoop(loop.steps, loop.bpm, std::string(loop.steps).size() == 16 ? 4 : 2), kRhythmOnly);
        INFO(loop.name << ": " << r.bpm << " or " << r.bpmAlternative);
        CHECK(r.bpm == Catch::Approx(loop.bpm).epsilon(0.0005));
        CHECK(r.bpmConfidence > 0.3);
    }
}

TEST_CASE("a loop of one bar gives the exact tempo") {
    const auto r = dsp::analyse(drumLoop("K-hhS-h-K-K-S-hh", 93.0, 1), kRhythmOnly);
    CHECK(r.bpm == Catch::Approx(93.0).margin(0.01));
}

TEST_CASE("loose timing keeps the tempo, random hits have none") {
    dsp::Random random(21);
    const double step = 15.0 / 104.0;
    AudioData human = blank(16 * 8 * step + 0.5);
    const std::string pattern = "K-h-S-h-K-k-S-h-";
    for (int i = 0; i < 128; ++i) {
        const char c = pattern[static_cast<std::size_t>(i % 16)];
        if (c == '-') continue;
        const double time = 0.05 + i * step + 0.012 * random.bipolar();
        addHit(human, time, c == 'h' ? 0.2f : 0.6f, c == 'K' || c == 'k' ? 80.0 : 0.0, c == 'h' ? 0.015 : 0.06, random);
    }
    const auto r = dsp::analyse(human, kRhythmOnly);
    CHECK(r.bpm == Catch::Approx(104.0).epsilon(0.005));
    CHECK(r.bpmConfidence > 0.3);

    AudioData chaos = blank(20.0);
    for (double t = 0.1; t < 19.5; t += 0.08 - 0.3 * std::log(1.0e-3 + random.unit())) addHit(chaos, t, 0.5f, 0.0, 0.02, random);
    CHECK(dsp::analyse(chaos, kRhythmOnly).bpmConfidence < 0.2);
}

// ------------------------------------------------------------------------------------- harmony
TEST_CASE("the key of chord progressions, in all keys and with bright and pure sounds") {
    struct Song { std::initializer_list<const char*> chords; int root; const char* scale; };
    const Song songs[] = {
        {{"C", "F", "G", "C"}, 0, "major"}, {{"F", "G", "C", "C"}, 0, "major"}, {{"Dm7", "G7", "Cmaj7", "C"}, 0, "major"},
        {{"Am", "Dm", "E7", "Am"}, 9, "minor"}, {{"Cm", "Ab", "Bb", "Cm"}, 0, "minor"}, {{"Am", "Em", "F", "G"}, 9, "minor"}};
    for (const auto& song : songs)
        for (const bool saw : {false, true})
            for (int shift = 0; shift < 12; shift += saw ? 1 : 5) {
                const auto r = dsp::analyse(chordSong(song.chords, shift, saw), kHarmonyOnly);
                INFO(*song.chords.begin() << "... moved by " << shift << (saw ? ", saw" : ", sine"));
                CHECK(r.key.root == (song.root + shift) % 12);
                CHECK(r.key.scale == song.scale);
                CHECK(r.keyConfidence > 0.5);
            }
}

TEST_CASE("chroma shows the notes of a chord and the tuning") {
    AudioData a = blank(2.0);
    for (const int pitch : {57, 60, 64}) addTone(a, 0.0, 2.0, pitch + 0.3, 0.2f, true);
    const auto r = dsp::analyse(a, kHarmonyOnly);
    CHECK(r.tuningCents == Catch::Approx(30.0).margin(2.0));
    for (int pc = 0; pc < 12; ++pc) {
        INFO(pitchClassName(pc));
        if (pc == 9 || pc == 0 || pc == 4) CHECK(r.chroma[static_cast<std::size_t>(pc)] > 0.5);
        else CHECK(r.chroma[static_cast<std::size_t>(pc)] < 0.2);
    }
}

TEST_CASE("drums, noise and single notes have no key") {
    CHECK(dsp::analyse(drumLoop("K-H-S-H-K-H-S-H-", 120.0, 4), kHarmonyOnly).keyConfidence < 0.25);
    AudioData noise = blank(4.0);
    addNoise(noise, 0.3f);
    CHECK(dsp::analyse(noise, kHarmonyOnly).keyConfidence < 0.2);
    AudioData note = blank(2.0);
    addTone(note, 0.0, 2.0, 60, 0.3f, true);
    CHECK(dsp::analyse(note, kHarmonyOnly).keyConfidence < 0.2);
}

// ------------------------------------------------------------------------------------ pictures
TEST_CASE("the spectrogram shows level, frequency and time") {
    AudioData a = blank(2.0);
    addSine(a, 440.0, 0.0, 1.0, 2.0, 0.0, 0.01);
    const auto s = dsp::spectrogram(a, {.columns = 100, .rows = 120, .lowHz = 30.0, .highHz = 16000.0});
    REQUIRE(s.columns == 100);
    REQUIRE(s.rows == 120);
    REQUIRE(s.db.size() == 12000);
    CHECK(s.seconds == Catch::Approx(2.0));
    const int row = s.rowAt(440.0);
    CHECK(s.rowHz(row) == Catch::Approx(440.0).epsilon(0.05));
    CHECK(s.at(75, row) == Catch::Approx(0.0).margin(1.5));
    CHECK(s.at(20, row) == static_cast<float>(kSilenceDb));
    for (int r = 0; r < s.rows; ++r)
        if (std::abs(r - row) > 4) CHECK(s.at(75, r) < -40.0f);
    CHECK(s.rowAt(10.0) == -1);
    CHECK(s.rowAt(17000.0) == -1);
    CHECK(s.rowAt(30.0) == 0);
}

TEST_CASE("spectrogram rows are comparable: white noise rises by 3 dB per octave everywhere") {
    AudioData a = blank(4.0);
    addNoise(a, 0.3f);
    const auto s = dsp::spectrogram(a, {.columns = 8, .rows = 90, .lowHz = 100.0, .highHz = 12800.0});
    const auto mean = [&](double hz) {
        double sum = 0.0;
        const int centre = s.rowAt(hz);
        for (int c = 0; c < s.columns; ++c)
            for (int r = centre - 3; r <= centre + 3; ++r) sum += s.at(c, r) / (7.0 * s.columns);
        return sum;
    };
    for (double hz = 200.0; hz < 6000.0; hz *= 2.0) CHECK(mean(hz * 2.0) - mean(hz) == Catch::Approx(3.0).margin(1.0));
}

TEST_CASE("spectrogram of very short and empty audio") {
    AudioData tiny = blank(0.001);
    addSine(tiny, 1000.0, 0.0);
    const auto s = dsp::spectrogram(tiny, {.columns = 32, .rows = 16});
    CHECK(s.db.size() == 512);
    CHECK(std::all_of(s.db.begin(), s.db.end(), [](float v) { return std::isfinite(v); }));
    CHECK(dsp::spectrogram(AudioData{}).db.empty());
}

TEST_CASE("the waveform histogram shows range and distribution") {
    AudioData a = blank(1.0, 48000.0, 1);
    addSine(a, 100.0, -6.02, 0.5, 1.0);
    const auto h = dsp::waveformHistogram(a, 10, 101);
    REQUIRE(h.columns == 10);
    REQUIRE(h.density.size() == 1010);
    CHECK(h.at(0, 50) == Catch::Approx(1.0));       // silence sits in the middle row
    CHECK(h.range[0].rms == 0.0f);
    CHECK(h.range[7].low == Catch::Approx(-0.5).margin(0.001));
    CHECK(h.range[7].high == Catch::Approx(0.5).margin(0.001));
    CHECK(h.range[7].rms == Catch::Approx(0.3536).margin(0.001));
    CHECK(h.at(7, 75) > h.at(7, 50));               // a sine spends more time at its peaks than at zero
    for (int c = 0; c < 10; ++c) {
        double sum = 0.0;
        for (int r = 0; r < 101; ++r) sum += h.at(c, r);
        CHECK(sum == Catch::Approx(1.0).margin(1.0e-3));
    }

    AudioData loud = blank(0.0001, 48000.0, 1);     // fewer samples than columns, beyond full scale
    for (auto& v : loud.channels[0]) v = 4.0f;
    CHECK(dsp::waveformHistogram(loud, 20, 11).at(19, 10) == Catch::Approx(1.0));
    for (auto& v : loud.channels[0]) v = 4.0e30f;   // not audio: a broken device. It counts as silence
    CHECK(dsp::waveformHistogram(loud, 20, 11).at(19, 5) == Catch::Approx(1.0));
    CHECK(dsp::waveformHistogram(a, 0, 10).density.empty());
}
