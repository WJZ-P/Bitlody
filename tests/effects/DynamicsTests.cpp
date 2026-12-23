#include "Harness.h"
#include "devices/effects/CompressorCurve.h"
#include "devices/effects/EffectCurves.h"
#include "dsp/Analysis.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

double gainOf(double db) { return std::pow(10.0, db / 20.0); }

// A tone whose level changes suddenly. High enough that a peak detector sees a steady level.
std::vector<float> steps(const std::vector<std::pair<double, std::size_t>>& levels, double hz = 12000.0, double sampleRate = 48000.0) {
    std::vector<float> x;
    for (const auto& [db, frames] : levels)
        for (std::size_t i = 0; i < frames; ++i) x.push_back(static_cast<float>(gainOf(db) * std::cos(2.0 * std::numbers::pi * hz * static_cast<double>(x.size()) / sampleRate)));
    return x;
}
// Level of a 12 kHz cosine at 48 kHz: every other sample is a peak.
double levelAt(const std::vector<float>& x, std::size_t i) { return toDecibel(std::max({std::abs(x[i]), std::abs(x[i + 1])})); }

// True-peak meter: 16 times oversampling with a windowed sinc. The more samples it uses on each side, the
// steeper it is at half the sample rate, and there every meter reads something else.
class PeakMeter {
public:
    PeakMeter(int samples, double beta) : half_(samples), kernel_(static_cast<std::size_t>(kFactor * 2 * samples + 1)) {
        const auto bessel = [](double x) {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 40; ++k) { term *= (0.5 * x / k) * (0.5 * x / k); sum += term; }
            return sum;
        };
        for (std::size_t i = 0; i < kernel_.size(); ++i) {
            const double t = static_cast<double>(i) / kFactor - half_, edge = t / half_;
            kernel_[i] = (t == 0.0 ? 1.0 : std::sin(std::numbers::pi * t) / (std::numbers::pi * t)) * bessel(beta * std::sqrt(std::max(0.0, 1.0 - edge * edge))) / bessel(beta);
        }
    }
    double read(const std::vector<float>& x) const {
        double highest = 0.0;
        for (int i = half_; i + half_ < static_cast<int>(x.size()); ++i)
            for (int phase = 0; phase < kFactor; ++phase) {
                double sum = 0.0;
                for (int k = 1 - half_; k <= half_; ++k) sum += x[static_cast<std::size_t>(i + k)] * kernel_[static_cast<std::size_t>(kFactor * (half_ - k) + phase)];
                highest = std::max(highest, std::abs(sum));
            }
        return highest;
    }

private:
    static constexpr int kFactor = 16;
    int half_;
    std::vector<double> kernel_;
};
double truePeak(const std::vector<float>& x) { return PeakMeter(32, 8.0).read(x); }      // like a good converter

}  // namespace

// ------------------------------------------------------------------------------------- compressor
TEST_CASE("compressor: the curve") {
    const CompressorCurve hard{-20, 4, 0}, soft{-20, 4, 12};
    CHECK(compressorReductionDb(hard, -30) == 0.0);
    CHECK(compressorReductionDb(hard, -8) == Catch::Approx(9));
    CHECK(compressorReductionDb(soft, -27) == 0.0);
    CHECK(compressorReductionDb(soft, -13) == Catch::Approx(compressorReductionDb(hard, -13)));
    CHECK(compressorReductionDb(soft, -20) == Catch::Approx(0.75 * 1.5));     // in the middle of the knee
    CHECK(compressorReductionDb({-20, 1, 6}, 0) == 0.0);
    double last = 0.0;
    for (double db = -40; db < 6; db += 0.1) {      // no steps, never decreasing
        const double r = compressorReductionDb(soft, db);
        CHECK(r >= last);
        CHECK(r - last < 0.1);
        last = r;
    }
}

TEST_CASE("compressor: steady signals follow the curve") {
    for (const double ratio : {1.5, 4.0, 30.0})
        for (const double knee : {0.0, 12.0})
            for (const double level : {-40.0, -26.0, -20.0, -12.0, -3.0, 0.0})
                for (const bool rms : {false, true}) {
                    Rig rig("compressor", {{"threshold", -22}, {"ratio", ratio}, {"knee", knee}, {"attack", 5}, {"release", 200}, {"makeup", 3}, {"detector", rms ? 1 : 0}});
                    const auto x = steps({{level, 48000}});
                    const auto out = rig.run({x, x});
                    const double detected = rms ? level - 3.0103 : level;
                    INFO("ratio " << ratio << " knee " << knee << " level " << level << " rms " << rms);
                    CHECK(levelAt(out.l, 47000) == Catch::Approx(level + 3 - compressorReductionDb({-22, ratio, knee}, detected)).margin(0.05));
                    CHECK(rig.device->visuals.values[0].load() == Catch::Approx(detected).margin(0.05));
                    CHECK(rig.device->visuals.reductionDb.load() == Catch::Approx(compressorReductionDb({-22, ratio, knee}, detected)).margin(0.05));
                }
    // Low notes too: the detector does not lose the level between two peaks.
    Rig rig("compressor", {{"threshold", -20}, {"ratio", 4}, {"knee", 0}, {"attack", 1}, {"release", 300}});
    const auto out = rig.run(stereoSine(60, gainOf(-8), 96000));
    CHECK(toDecibel(peak(out.l, 80000)) == Catch::Approx(-8 - 9).margin(0.3));
}

TEST_CASE("compressor: attack and release take the time that is set") {
    for (const auto& [attack, release] : std::vector<std::pair<double, double>>{{1, 50}, {10, 120}, {50, 500}}) {
        Rig rig("compressor", {{"threshold", -30}, {"ratio", 4}, {"knee", 0}, {"attack", attack}, {"release", release}});
        const std::size_t change = 24000, back = change + 96000;
        const auto x = steps({{-40, change}, {-10, back - change}, {-29.9, 96000}});
        const auto out = rig.run({x, x});
        const auto latency = static_cast<std::size_t>(rig.device->latency());
        const double full = 15.0;       // dB of reduction: 20 dB over at 4:1
        const auto after = [&](std::size_t start, double ms) { return start + latency + static_cast<std::size_t>(ms * 48); };
        INFO("attack " << attack << " release " << release);
        CHECK(-10 - levelAt(out.l, after(change, attack)) == Catch::Approx(full * 0.632).margin(0.5));
        CHECK(-10 - levelAt(out.l, after(change, attack * 5)) == Catch::Approx(full).margin(0.3));
        CHECK(-29.9 - levelAt(out.l, after(back, release)) == Catch::Approx(full * 0.368).margin(1.2));
    }
}

TEST_CASE("compressor: sidechain, its filter, listening and parallel mix") {
    const Stereo pad = stereoSine(1000, 0.25, 48000);
    const Stereo kick = stereoSine(60, 0.8, 48000);
    const ParamValues settings = {{"threshold", -30}, {"ratio", 10}, {"knee", 0}, {"attack", 1}, {"release", 100}};
    {
        Rig rig("compressor", settings);
        const auto out = rig.run(pad, 256, &kick);
        CHECK(rig.device->visuals.values[2].load() == 1.0f);
        const double expected = toDecibel(0.25) - compressorReductionDb({-30, 10, 0}, toDecibel(0.8));
        CHECK(toDecibel(std::abs(tone(out.l, 1000, 48000, 24000))) == Catch::Approx(expected).margin(0.4));
        const auto silent = rig.run(pad, 256, nullptr);     // back to its own signal
        CHECK(rig.device->visuals.values[2].load() == 0.0f);
    }
    {
        ParamValues v = settings;
        v["sc_low_cut"] = 1000;     // the kick no longer counts
        Rig rig("compressor", v);
        const auto out = rig.run(pad, 256, &kick);
        CHECK(std::abs(tone(out.l, 1000, 48000, 24000)) == Catch::Approx(0.25).epsilon(0.01));
    }
    {
        ParamValues v = settings;
        v["sc_listen"] = 1;
        Rig rig("compressor", v);
        const auto out = rig.run(pad, 256, &kick);
        CHECK(std::abs(tone(out.l, 60, 48000, 24000)) == Catch::Approx(0.8).epsilon(0.01));
        CHECK(std::abs(tone(out.l, 1000, 48000, 24000)) < 0.001);
    }
    {
        ParamValues v = settings;
        v["mix"] = 50;
        Rig rig("compressor", v);
        const auto out = rig.run(pad);
        const double full = gainOf(-compressorReductionDb({-30, 10, 0}, toDecibel(0.25)));
        CHECK(std::abs(tone(out.l, 1000, 48000, 24000)) == Catch::Approx(0.25 * 0.5 * (1.0 + full)).epsilon(0.02));   // no comb filter: in phase
    }
}

TEST_CASE("compressor: lookahead catches the peak that arrives with it") {
    const auto x = steps({{-60, 9600}, {-6, 9600}});
    double previous = 1.0e9;
    for (const double lookahead : {0.0, 1.0, 3.0}) {
        Rig rig("compressor", {{"threshold", -30}, {"ratio", 20}, {"knee", 0}, {"attack", 0.5}, {"release", 300}, {"lookahead", lookahead}});
        const auto out = rig.run({x, x});
        const auto start = 9600 + static_cast<std::size_t>(rig.device->latency());
        const double overshoot = peak(out.l, start, start + 48);
        INFO("lookahead " << lookahead);
        CHECK(overshoot < previous * 0.8);
        previous = overshoot;
    }
    CHECK(toDecibel(previous) < -28.0);
}

TEST_CASE("compressor: auto makeup is half of the reduction at full scale") {
    CHECK(compressorAutoMakeupDb({-20, 4, 6}) == Catch::Approx(7.5));
    Rig rig("compressor", {{"threshold", -20}, {"ratio", 4}, {"auto_makeup", 1}});
    const auto x = steps({{-50, 9600}});
    CHECK(levelAt(rig.run({x, x}).l, 9000) == Catch::Approx(-42.5).margin(0.05));
}

// ---------------------------------------------------------------------------------------- limiter
TEST_CASE("limiter: never above the ceiling, not even between the samples") {
    std::map<std::string, std::vector<float>> nasty;
    nasty["quarter rate sine, peaks between the samples"] = sine(12000, 4.0, 24000, 48000, 0.125);
    nasty["drifting high sine"] = sine(11987.3, 3.0, 24000);
    nasty["17 kHz"] = sine(17000, 2.0, 24000);
    nasty["low sine"] = sine(35, 8.0, 48000);
    nasty["noise"] = noise(8.0, 24000);
    {
        std::vector<float> x(24000);
        dsp::Random random(3);
        for (int i = 0; i < 200; ++i) x[static_cast<std::size_t>(random.unit() * 23999.0f)] = random.bipolar() * 30.0f;
        nasty["single spikes"] = x;
        for (std::size_t i = 0; i < x.size(); ++i) x[i] = (i / 37) % 2 ? 6.0f : -6.0f;
        nasty["square"] = x;
        for (std::size_t i = 0; i < x.size(); ++i) x[i] = (i / 1500) % 2 ? 0.05f * random.bipolar() : 10.0f * random.bipolar();
        nasty["bursts"] = x;
        for (std::size_t i = 0; i < x.size(); ++i) x[i] = i < 12000 ? 0.0f : 1000.0f;
        nasty["huge step"] = x;
    }
    for (auto& [name, x] : nasty) x.resize(x.size() + 480);         // the end is inside, too: a signal that is cut off has peaks of its own
    const PeakMeter steep(32, 8.0), flat(12, 6.0);                  // like a good converter, and like a simple meter
    for (const auto& [name, x] : nasty)
        for (const double release : {5.0, 100.0})
            for (const bool automatic : {false, true}) {
                Rig rig("limiter", {{"ceiling", -1}, {"release", release}, {"auto_release", automatic}, {"gain", 6}});
                const auto out = rig.run({x, x});
                INFO(name << ", release " << release << " auto " << automatic);
                CHECK(peak(out.l) <= gainOf(-1.0) * (1.0 + 1.0e-6));
                CHECK(toDecibel(steep.read(out.l)) <= -1.0);
                CHECK(toDecibel(steep.read(out.l)) > -1.6);         // but it uses the room
                CHECK(toDecibel(flat.read(out.l)) <= -1.0);
                AudioData heard;                                    // what the analysis tells an AI
                heard.channels = {out.l};
                CHECK(dsp::analyse(heard, {.rhythm = false, .harmony = false}).truePeakDb <= -1.0);
            }
}

TEST_CASE("limiter: switching true peak on does not remember what was loud before") {
    Rig rig("limiter", {{"ceiling", 0}, {"true_peak", 1}, {"release", 100}});
    rig.run(stereoSine(1000, 8.0, 4800));                           // the detector is full of this when it is switched off
    rig.set("true_peak", 0);
    rig.run(Stereo(48000 * 8));
    rig.set("true_peak", 1);
    const auto x = stereoSine(1000, 0.5, 4800);
    CHECK(difference(rig.run(x).l, x.l, static_cast<std::size_t>(rig.device->latency())) < 1.0e-6);
}

TEST_CASE("limiter: without true peak it only looks at the samples") {
    const auto x = sine(12000, 1.2, 24000, 48000, 0.125);       // samples at 0.85, real peaks at 1.2
    Rig samples("limiter", {{"ceiling", 0}, {"true_peak", 0}}), between("limiter", {{"ceiling", 0}, {"true_peak", 1}});
    const auto a = samples.run({x, x}), b = between.run({x, x});
    CHECK(peak(a.l, 1000) == Catch::Approx(1.2 / std::numbers::sqrt2).epsilon(0.001));
    CHECK(truePeak(a.l) > 1.15);
    CHECK(truePeak(b.l) <= 1.0);
    CHECK(truePeak(b.l) > 0.97);
}

TEST_CASE("limiter: gain reduction starts before the peak and has no edges") {
    std::vector<float> x(9600, 0.1f);
    for (std::size_t i = 5000; i < 5010; ++i) x[i] = 2.0f;
    Rig rig("limiter", {{"ceiling", 0}, {"release", 50}, {"auto_release", 0}, {"true_peak", 0}});
    const auto out = rig.run({x, x});
    const auto at = 5000 + static_cast<std::size_t>(rig.device->latency());
    CHECK(out.l[at] == Catch::Approx(1.0).margin(0.001));
    CHECK(out.l[at - 1] < 0.055);                               // turned down already
    CHECK(out.l[at - 140] == Catch::Approx(0.1));               // but not long before
    for (std::size_t i = at - 130; i + 1 < at; ++i) CHECK(std::abs(out.l[i + 1] - out.l[i]) < 0.0012f);
    CHECK(out.l[at + 9 + 2400] > 0.1 * (1.0 - 0.5 * 0.45));    // released by two thirds after the release time
    CHECK(out.l[at + 9 + 2400] < 0.1 * (1.0 - 0.5 * 0.25));
}

TEST_CASE("limiter: both channels get the same gain") {
    Rig rig("limiter", {{"ceiling", 0}, {"gain", 12}});
    const auto out = rig.run({sine(500, 0.8, 24000), sine(500, 0.2, 24000)});
    CHECK(rms(out.l, 12000) / rms(out.r, 12000) == Catch::Approx(4.0).epsilon(0.001));
    CHECK(rig.device->visuals.reductionDb.load() == Catch::Approx(12 + toDecibel(0.8)).margin(0.2));
}

// ------------------------------------------------------------------------------------------- gate
TEST_CASE("gate: threshold, hysteresis, hold and release") {
    // Loud, then between the two thresholds, then quiet.
    const auto x = steps({{-60, 9600}, {-20, 9600}, {-34, 9600}, {-45, 48000}});
    Rig rig("gate", {{"threshold", -30}, {"hysteresis", 8}, {"attack", 1}, {"hold", 100}, {"release", 200}, {"range", -80}});
    const auto out = rig.run({x, x});
    CHECK(rig.device->latency() == 0);
    CHECK(peak(out.l, 0, 9600) == 0.0);
    CHECK(levelAt(out.l, 9600 + 60) == Catch::Approx(-20).margin(0.1));         // open after the attack
    CHECK(levelAt(out.l, 28000) == Catch::Approx(-34).margin(0.01));            // hysteresis keeps it open
    const std::size_t quiet = 28800;
    CHECK(levelAt(out.l, quiet + 4700) == Catch::Approx(-45).margin(0.01));     // hold
    CHECK(levelAt(out.l, quiet + 4800 + 4800 + 300) == Catch::Approx(-45 - 40).margin(3));      // half of the release
    CHECK(peak(out.l, quiet + 4800 + 9600 + 1200) == 0.0);                      // closed
}

TEST_CASE("gate: range and sidechain") {
    const auto x = steps({{-50, 24000}});
    Rig rig("gate", {{"threshold", -30}, {"range", -12}});
    CHECK(levelAt(rig.run({x, x}).l, 23000) == Catch::Approx(-62).margin(0.05));
    CHECK(rig.device->visuals.reductionDb.load() == Catch::Approx(12).margin(0.05));

    Stereo key(48000);
    for (std::size_t i = 24000; i < 36000; ++i) key.l[i] = i % 2 ? 0.5f : -0.5f;
    Rig chopped("gate", {{"threshold", -30}, {"attack", 1}, {"hold", 0}, {"release", 20}});
    const auto pad = stereoSine(1000, 0.3, 48000);
    const auto out = chopped.run(pad, 256, &key);
    CHECK(peak(out.l, 0, 23900) == 0.0);
    CHECK(peak(out.l, 25000, 35000) == Catch::Approx(0.3).epsilon(0.001));
    CHECK(peak(out.l, 40000) == 0.0);

    // A gate that listens to highs only stays closed for a bass note.
    Rig filtered("gate", {{"threshold", -30}, {"sc_low_cut", 4000}});
    CHECK(peak(filtered.run(stereoSine(60, 0.5, 24000)).l, 2000) == 0.0);
}

// -------------------------------------------------------------------------------------- transient
TEST_CASE("transient shaper: hits and tails, independent of the level") {
    std::vector<float> hit(48000);
    const auto carrier = noise(1.0, hit.size(), 5);
    for (std::size_t i = 9600; i < hit.size(); ++i) hit[i] = carrier[i] * static_cast<float>(0.5 * std::exp(-static_cast<double>(i - 9600) / 7000.0));
    const auto gains = [&](const ParamValues& v, float level) {
        std::vector<float> x = hit;
        for (auto& s : x) s *= level;
        Rig rig("transient", v);
        const auto out = rig.run({x, x});
        return std::pair{toDecibel(rms(out.l, 9600, 9900) / rms(x, 9600, 9900)), toDecibel(rms(out.l, 24000, 30000) / rms(x, 24000, 30000))};
    };
    for (const float level : {1.0f, 0.1f}) {
        INFO("level " << level);
        const auto more = gains({{"attack", 80}}, level), less = gains({{"attack", -80}}, level);
        CHECK(more.first > 4.0);
        CHECK(std::abs(more.second) < 0.8);
        CHECK(less.first < -4.0);
        const auto longer = gains({{"sustain", 60}}, level), shorter = gains({{"sustain", -60}}, level);
        CHECK(std::abs(longer.first) < 1.0);
        CHECK(longer.second > 3.0);
        CHECK(shorter.second < -3.0);
    }
    // A steady tone has neither.
    Rig rig("transient", {{"attack", 100}, {"sustain", 100}});
    const auto out = rig.run(stereoSine(200, 0.5, 96000));
    CHECK(rms(out.l, 48000) == Catch::Approx(0.5 / std::numbers::sqrt2).epsilon(0.12));
}

// ----------------------------------------------------------------------------------------- ducker
TEST_CASE("ducker: the shape") {
    const DuckerShape s{0.1, 0.2, 0.5, 0.0};
    CHECK(duckerAmount(s, 0.0) == 0.0);
    CHECK(duckerAmount(s, 0.05) == Catch::Approx(0.5));
    CHECK(duckerAmount(s, 0.2) == 1.0);
    CHECK(duckerAmount(s, 0.55) == Catch::Approx(0.5));
    CHECK(duckerAmount(s, 0.9) == 0.0);
    CHECK(duckerAmount({0.1, 0.2, 0.5, 0.6}, 0.55) > 0.6);      // comes back late
    CHECK(duckerAmount({0.1, 0.2, 0.5, -0.6}, 0.55) < 0.4);
    // A release that is too long is cut by the next cycle without a jump.
    const DuckerShape cut{0.1, 0.4, 1.0, 0.0};
    CHECK(duckerAmount(cut, 0.0) == Catch::Approx(duckerAmount(cut, 0.999999)).margin(1e-4));
}

TEST_CASE("ducker: follows the song position") {
    const Stereo ones(std::vector<float>(96000, 1.0f), std::vector<float>(96000, 1.0f));
    const ParamValues v = {{"depth", 100}, {"attack", 0}, {"hold", 20}, {"release", 40}, {"curve", 0}};
    Rig rig("ducker", v);
    rig.info.playing = true;
    const auto out = rig.run(ones);
    for (int beat = 0; beat < 4; ++beat) {      // 24000 frames per beat at 120 bpm
        const auto at = static_cast<std::size_t>(beat) * 24000;
        INFO("beat " << beat);
        CHECK(out.l[at + 2400] < 0.001f);
        CHECK(out.l[at + 4800 + 4800] == Catch::Approx(0.5).margin(0.01));
        CHECK(out.l[at + 20000] == 1.0f);
    }
    // Starting in the middle of the song gives the same result there.
    Rig late("ducker", v);
    late.info.playing = true;
    late.info.beat = 1.5;
    const auto part = late.run(ones);
    for (std::size_t i = 1000; i < 50000; i += 777) CHECK(part.l[i] == Catch::Approx(out.l[(i + 36000) % 24000 + 24000]).margin(0.002));
}
