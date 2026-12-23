// What every audio effect must fulfil, whatever it does.
#include "Harness.h"
#include "dsp/Filters.h"
#include "support/Patience.h"

#include <catch_amalgamated.hpp>

#include <array>
#include <chrono>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

std::vector<const DeviceSpec*> audioEffects() {
    std::vector<const DeviceSpec*> list;
    for (const auto& s : allEffects())
        if (s.kind == DeviceKind::audioEffect) list.push_back(&s);
    return list;
}

// Settings with which an effect promises to leave the sound alone.
const std::map<std::string, ParamValues>& neutralSettings() {
    static const std::map<std::string, ParamValues> values = {
        {"eq", {}}, {"filter", {{"mix", 0}}}, {"compressor", {{"ratio", 1}}}, {"limiter", {{"ceiling", 0}}}, {"gate", {{"range", 0}}}, {"transient", {}},
        {"ducker", {{"depth", 0}}}, {"saturator", {{"drive", 0}}}, {"crusher", {}}, {"lofi", {}}, {"delay", {{"mix", 0}}}, {"reverb", {{"mix", 0}}},
        {"chorus", {{"mix", 0}}}, {"flanger", {{"mix", 0}}}, {"phaser", {{"mix", 0}}}, {"tremolo", {{"depth", 0}}}, {"stereo", {}}, {"stutter", {{"chance", 0}}}};
    return values;
}

double randomValue(const ParamSpec& p, dsp::Random& random) {
    const float r = random.unit();
    if (r < 0.15f) return p.min;
    if (r < 0.3f) return p.max;
    return p.fromNormal(random.unit());
}

void setRandomly(Rig& rig, dsp::Random& random, float part = 1.0f) {
    for (const auto& p : rig.spec.params)
        if (random.unit() < part) rig.set(p.id, randomValue(p, random));
}

}  // namespace

TEST_CASE("neutral settings are transparent") {
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        REQUIRE(neutralSettings().count(spec->type) == 1);
        for (const double rate : {44100.0, 48000.0, 96000.0}) {
            Rig rig(spec->type, neutralSettings().at(spec->type), rate);
            rig.info.playing = true;
            Stereo in = stereoNoise(0.25, 30000);      // peaks between the samples stay below the ceiling of the limiter
            const auto tone = sine(997, 0.2, in.size(), rate);
            for (std::size_t i = 0; i < in.size(); ++i) in.l[i] += tone[i];
            const Stereo out = rig.run(in, 300);
            const auto latency = static_cast<std::size_t>(rig.device->latency());
            CHECK(toDecibel(difference(out.l, in.l, latency)) < -120.0);
            CHECK(toDecibel(difference(out.r, in.r, latency)) < -120.0);
            CHECK(peak(out.l, 0, latency) == 0.0);
        }
    }
}

TEST_CASE("latency does not depend on the parameters") {
    dsp::Random random(5);
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        Rig rig(spec->type);
        const int latency = rig.device->latency();
        CHECK(latency >= 0);
        CHECK(latency < 480);
        for (int i = 0; i < 20; ++i) {
            setRandomly(rig, random);
            rig.run(Stereo(64));
            CHECK(rig.device->latency() == latency);
        }
    }
}

TEST_CASE("the block size does not change the sound") {
    dsp::Random random(11);
    for (const auto* spec : audioEffects()) {
        for (int variant = 0; variant < 6; ++variant) {
            ParamValues values;
            if (variant > 0)
                for (const auto& p : spec->params) values[p.id] = randomValue(p, random);
            INFO("effect " << spec->type << " variant " << variant);
            const Stereo in = stereoNoise(0.4, 24000);
            std::vector<Stereo> results;
            for (const int block : {4096, 256, 37, 1}) {
                Rig rig(spec->type, values);
                rig.info.playing = variant % 2 == 0;
                rig.info.beat = 3.3;
                results.push_back(rig.run(in, block));
            }
            for (std::size_t i = 1; i < results.size(); ++i) {
                CHECK(toDecibel(difference(results[i].l, results[0].l)) < -90.0);
                CHECK(toDecibel(difference(results[i].r, results[0].r)) < -90.0);
            }
        }
    }
}

TEST_CASE("nothing breaks: silence, constant input, noise, extreme and jumping parameters") {
    dsp::Random random(23);
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        for (int signal = 0; signal < 16; ++signal) {
            constexpr std::array<double, 4> rates = {48000.0, 44100.0, 192000.0, 22050.0};
            Rig rig(spec->type, {}, rates[static_cast<std::size_t>(signal / 4)]);
            rig.info.playing = signal % 2 == 0;
            double highest = 0.0;
            for (int step = 0; step < 150; ++step) {
                setRandomly(rig, random, step % 3 == 0 ? 1.0f : 0.1f);
                if (random.unit() < 0.05f) rig.info.beat = 100.0 * static_cast<double>(random.unit());   // transport jumps
                if (random.unit() < 0.05f) rig.info.playing = !rig.info.playing;
                rig.info.bpm = 20.0 + 380.0 * static_cast<double>(random.unit());
                const int kind = signal % 4;
                Stereo x = kind == 0 ? Stereo(1000) : kind == 1 ? stereoNoise(1.0, 1000, static_cast<std::uint32_t>(step + 1)) : kind == 2 ? stereoSine(60, 1.0, 1000) : Stereo(std::vector<float>(1000, 1.0f), std::vector<float>(1000, -1.0f));
                x = rig.run(std::move(x), 1 + static_cast<int>(random.unit() * 600.0f));
                REQUIRE(allFinite(x.l));
                REQUIRE(allFinite(x.r));
                highest = std::max({highest, peak(x.l), peak(x.r)});
            }
            INFO("run " << signal);
            if (spec->type != "eq") CHECK(highest < 300.0);     // eight bands may add up to any gain
        }
    }
}

TEST_CASE("parameters that jump do not click") {
    // A low tone goes in. A click would show as a burst above 6 kHz that is neither there before nor after.
    constexpr std::size_t kBefore = 72000, kAfter = 48000;
    const auto highs = [](std::vector<float> x) {
        std::array<dsp::Svf, 4> filters;
        for (auto& f : filters) f.set(6000.0, 0.7, 48000.0);
        for (auto& v : x)
            for (auto& f : filters) v = f.process(v).high;
        return x;
    };
    for (const auto* spec : audioEffects()) {
        for (const auto& p : spec->params) {
            if (spec->type == "eq" && p.group > "Band 3" && p.group < "Band 9") continue;       // the other bands are the same code
            std::vector<std::pair<double, double>> jumps = {{p.min, p.max}, {p.max, p.min}, {p.def, p.max}};
            if (p.isChoice()) {
                jumps.clear();
                for (std::size_t c = 0; c + 1 < std::min<std::size_t>(p.choices.size(), 7); ++c) {
                    jumps.push_back({static_cast<double>(c), static_cast<double>(c + 1)});
                    jumps.push_back({static_cast<double>(c + 1), static_cast<double>(c)});
                }
            }
            for (const auto& [from, to] : jumps) {
                if (from == to) continue;
                Rig rig(spec->type, {{p.id, from}});
                rig.info.playing = true;
                Stereo x(sine(90, 0.5, kBefore + kAfter), sine(90, 0.5, kBefore + kAfter, 48000, 0.13));
                rig.run(x.l.data(), x.r.data(), static_cast<int>(kBefore), 128);
                rig.set(p.id, to);
                rig.run(x.l.data() + kBefore, x.r.data() + kBefore, static_cast<int>(kAfter), 128);
                const auto h = highs(x.l);
                const double usual = std::max(peak(h, 48000, kBefore), peak(h, kBefore + 24000)), burst = peak(h, kBefore, kBefore + 24000), level = std::max(0.5, peak(x.l, 48000));
                INFO(spec->type << " " << p.id << " from " << from << " to " << to);
                CHECK(toDecibel(std::max(1.0e-9, burst - 1.2 * usual) / level) < -50.0);
            }
        }
    }
}

TEST_CASE("broken input is swallowed") {
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        Rig rig(spec->type);
        Stereo bad = stereoNoise(0.3, 2000);
        bad.l[100] = std::numeric_limits<float>::quiet_NaN();
        bad.r[200] = std::numeric_limits<float>::infinity();
        bad.l[300] = -1.0e30f;
        Stereo sidechain = bad;
        const Stereo out = rig.run(bad, 256, &sidechain);
        CHECK(allFinite(out.l));
        CHECK(allFinite(out.r));
        const Stereo later = rig.run(stereoNoise(0.3, 192000));     // time enough for the echoes of the spikes to fade
        CHECK(allFinite(later.l));
        CHECK(peak(later.l, 144000) < 4.0);
        CHECK(peak(later.l, 144000) > 0.01);
    }
}

TEST_CASE("reset forgets everything") {
    dsp::Random random(31);
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        ParamValues values;
        for (const auto& p : spec->params) values[p.id] = randomValue(p, random);
        const Stereo in = stereoNoise(0.3, 9000);
        Rig used(spec->type, values), fresh(spec->type, values);
        used.run(stereoNoise(0.8, 30000, 9));
        used.device->reset();
        const Stereo a = used.run(in), b = fresh.run(in);
        CHECK(difference(a.l, b.l) == 0.0);
        CHECK(difference(a.r, b.r) == 0.0);
    }
}

TEST_CASE("after a reset the displays are those of a device that has not heard anything") {
    dsp::Random random(37);
    for (const auto& spec : allEffects()) {
        INFO("effect " << spec.type);
        ParamValues values;
        for (const auto& p : spec.params) values[p.id] = randomValue(p, random);
        Rig used(spec.type, values), fresh(spec.type, values);
        used.info.playing = true;
        used.run(stereoNoise(0.9, 20000));
        used.device->reset();
        const DeviceVisuals &shown = used.device->visuals, &rest = fresh.device->visuals;
        CHECK(shown.peakL.load() == 0.0f);
        CHECK(shown.peakR.load() == 0.0f);
        CHECK(shown.reductionDb.load() == 0.0f);
        CHECK(shown.voices.load() == 0);
        for (std::size_t i = 0; i < shown.values.size(); ++i) CHECK(shown.values[i].load() == rest.values[i].load());
    }
    for (const auto* type : {"compressor", "limiter", "gate"}) CHECK(Rig(type).device->visuals.values[0].load() <= -90.0f);     // a level in dB
}

TEST_CASE("processing never allocates") {
    dsp::Random random(47);
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        Rig rig(spec->type);
        rig.info.playing = true;
        Stereo x = stereoNoise(0.5, 4096);
        const NoAllocScope guard;
        for (int i = 0; i < 40; ++i) {
            for (int p = 0; p < static_cast<int>(rig.spec.params.size()); ++p) rig.device->setParam(p, static_cast<float>(randomValue(rig.spec.params[static_cast<std::size_t>(p)], random)));
            rig.run(x.l.data(), x.r.data(), 4096, 512);
            for (auto& v : x.l) v = std::clamp(v, -1.0f, 1.0f);
            for (auto& v : x.r) v = std::clamp(v, -1.0f, 1.0f);
        }
        rig.device->reset();
        CHECK(guard.count() == 0);
    }
}

TEST_CASE("the output level is published") {
    for (const auto* spec : audioEffects()) {
        INFO("effect " << spec->type);
        Rig rig(spec->type);
        const Stereo out = rig.run(stereoNoise(0.5, 48000), 480);
        CHECK(rig.device->visuals.peakL.load() == Catch::Approx(peak(out.l, 48000 - 480)));
        CHECK(rig.device->visuals.peakR.load() == Catch::Approx(peak(out.r, 48000 - 480)));
        std::vector<float> scope(100);
        rig.device->visuals.output.read(scope.data(), 100);
        CHECK(scope[99] == Catch::Approx(0.5f * (out.l[47999] + out.r[47999])));
    }
}

TEST_CASE("CPU load at 48 kHz", "[cpu]") {
    using Clock = std::chrono::steady_clock;
    for (const auto* spec : audioEffects()) {
        // The default preset and the most expensive of the others count.
        double worst = 0.0;
        for (std::size_t preset = 0; preset < spec->presets.size(); ++preset) {
            Rig rig(spec->type, spec->presets[preset].params, 48000.0, spec->presets[preset].state);
            rig.info.playing = true;
            Stereo x = stereoNoise(0.3, 12000);
            rig.run(x);
            double best = 1.0e9;    // other programs only ever make it slower
            for (int i = 0; i < 12; ++i) {
                x = stereoNoise(0.3, 12000, static_cast<std::uint32_t>(i + 2));
                const auto start = Clock::now();
                rig.run(x.l.data(), x.r.data(), 12000, 256);
                best = std::min(best, std::chrono::duration<double>(Clock::now() - start).count());
            }
            worst = std::max(worst, best / 0.25);
        }
        std::cout << "  CPU " << spec->type << ": " << worst * 100.0 << " % of a core\n";
#if defined(NDEBUG)
        CHECK(worst < (spec->type == "reverb" ? 0.02 : 0.01) * bitlody::testing::slowness());
#endif
    }
}
