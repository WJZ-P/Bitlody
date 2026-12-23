#include "Harness.h"
#include "dsp/Filters.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

ParamValues wet(const ParamValues& more = {}) {
    ParamValues values = {{"mix", 100}, {"predelay", 0}, {"low_cut", 20}, {"high_cut", 20000}, {"damping", 0}};
    for (const auto& [id, v] : more) values[id] = v;
    return values;
}

// Reverberation time in one octave: twice the time from -5 to -35 dB of the energy that is still to come.
double reverbTime(const std::vector<float>& response, double hz) {
    std::vector<double> energy(response.size() + 1, 0.0);
    dsp::Svf a, b;
    a.set(hz, 1.4, 48000.0);
    b.set(hz, 1.4, 48000.0);
    std::vector<double> band(response.size());
    for (std::size_t i = 0; i < response.size(); ++i) band[i] = static_cast<double>(b.process(a.process(response[i]).band).band);
    for (std::size_t i = response.size(); i-- > 0;) energy[i] = energy[i + 1] + band[i] * band[i];
    std::size_t from = 0, to = 0;
    while (energy[from] > energy[0] * std::pow(10.0, -0.5)) ++from;
    while (energy[to] > energy[0] * std::pow(10.0, -3.5)) ++to;
    return 2.0 * static_cast<double>(to - from) / 48000.0;
}

double levelDb(const std::vector<float>& x, double fromSeconds, double toSeconds) { return toDecibel(rms(x, static_cast<std::size_t>(fromSeconds * 48000), static_cast<std::size_t>(toSeconds * 48000))); }

}  // namespace

TEST_CASE("reverb: the decay is the one that is set, in every room") {
    for (const double decay : {0.3, 1.0, 3.0, 8.0})
        for (const double size : {0.0, 50.0, 100.0}) {
            if (decay < 0.5 && size > 60.0) continue;       // the first echoes of a large room take as long as this
            Rig rig("reverb", wet({{"decay", decay}, {"size", size}}));
            const auto response = rig.run(impulse(static_cast<std::size_t>(decay * 1.6 * 48000)));
            for (const double hz : {250.0, 1000.0, 4000.0}) {
                INFO("decay " << decay << " size " << size << " at " << hz << " Hz");
                CHECK(reverbTime(response.l, hz) == Catch::Approx(decay).epsilon(decay < 0.5 ? 0.2 : 0.1));
            }
        }
}

TEST_CASE("reverb: damping lets the highs fade first") {
    Rig rig("reverb", wet({{"decay", 3}, {"damping", 70}}));
    const auto response = rig.run(impulse(240000)).l;
    const double low = reverbTime(response, 250), middle = reverbTime(response, 2000), high = reverbTime(response, 9000);
    CHECK(low == Catch::Approx(3.0).epsilon(0.1));
    CHECK(middle < low);
    CHECK(high < 0.55 * low);
}

TEST_CASE("reverb: predelay, silence before it, and the first reflections") {
    for (const double predelay : {0.0, 100.0, 250.0}) {
        Rig rig("reverb", wet({{"predelay", predelay}, {"early", 100}, {"size", 40}}));
        const auto out = rig.run(impulse(48000));
        const auto start = static_cast<std::size_t>(predelay * 48.0);
        INFO("predelay " << predelay);
        CHECK(peak(out.l, 0, start) == 0.0);
        CHECK(peak(out.l, start, start + 1500) > 0.01);
    }
    Rig early("reverb", wet({{"early", 100}})), none("reverb", wet({{"early", 0}}));
    CHECK(rms(early.run(impulse(4800)).l, 0, 1500) > 1.4 * rms(none.run(impulse(4800)).l, 0, 1500));
    CHECK(early.device->latency() == 0);
}

TEST_CASE("reverb: a smooth tail instead of single echoes") {
    // The tail of a good reverb looks like noise: about 32 % of the samples lie outside of one standard deviation.
    for (const double size : {10.0, 50.0, 100.0}) {
        Rig rig("reverb", wet({{"decay", 4}, {"size", size}}));
        const auto out = rig.run(impulse(96000)).l;
        for (std::size_t at = 9600; at < 90000; at += 9600) {
            const double deviation = rms(out, at, at + 2400);
            int outside = 0;
            for (std::size_t i = at; i < at + 2400; ++i) outside += std::abs(out[i]) > deviation ? 1 : 0;
            INFO("size " << size << " after " << at / 48 << " ms");
            CHECK(outside / 2400.0 == Catch::Approx(0.317).margin(0.06));
        }
        // Without pitch: no frequency rings longer than the rest.
        double highest = 0.0, sum = 0.0;
        int count = 0;
        for (double hz = 200.0; hz < 4000.0; hz += 7.3, ++count) {
            const double a = std::abs(tone(out, hz, 48000, 48000, 96000));
            highest = std::max(highest, a);
            sum += a * a;
        }
        CHECK(toDecibel(highest / std::sqrt(sum / count)) < 13.0);
    }
}

TEST_CASE("reverb: both sides are different, and one when narrow") {
    Rig wide("reverb", wet()), narrow("reverb", wet({{"width", 0}}));
    const auto in = noise(0.2, 96000);
    const auto a = wide.run({in, in}), b = narrow.run({in, in});
    double both = 0.0;
    for (std::size_t i = 24000; i < 96000; ++i) both += static_cast<double>(a.l[i]) * a.r[i] / 72000.0;
    CHECK(std::abs(both / (rms(a.l, 24000) * rms(a.r, 24000))) < 0.3);
    CHECK(rms(a.l, 24000) / rms(a.r, 24000) == Catch::Approx(1.0).epsilon(0.15));
    CHECK(difference(b.l, b.r) == 0.0);
}

TEST_CASE("reverb: about as loud as the sound that goes in") {
    for (const double decay : {0.4, 2.0, 10.0, 60.0})
        for (const double size : {5.0, 50.0, 100.0}) {
            Rig rig("reverb", wet({{"decay", decay}, {"size", size}}));
            const auto in = stereoNoise(0.2, 48000 * 12);
            const double level = toDecibel(rms(rig.run(in).l, 48000 * 10) / rms(in.l));
            INFO("decay " << decay << " size " << size << ": " << level << " dB");
            CHECK(level > (decay < 1.0 && size > 60.0 ? -13.0 : -9.0));        // a large room whose walls swallow everything is quiet
            CHECK(level < 6.0);
        }
}

TEST_CASE("reverb: freeze holds the sound for ever and lets nothing in") {
    Rig rig("reverb", wet({{"mod_depth", 80}, {"damping", 60}, {"early", 100}}));
    rig.run(stereoNoise(0.3, 48000));
    rig.set("freeze", 1);
    rig.run(Stereo(48000));
    const auto start = rig.run(Stereo(96000));
    for (int i = 0; i < 28; ++i) rig.run(stereoNoise(0.9, 96000, 3));
    const auto end = rig.run(Stereo(96000));
    CHECK(std::abs(levelDb(end.l, 0, 2) - levelDb(start.l, 0, 2)) < 0.2);
    CHECK(levelDb(start.l, 0, 2) > -40.0);
    CHECK(rig.device->tailSeconds() > 1.0e4);
    rig.set("freeze", 0);
    rig.run(Stereo(48000 * 9));
    CHECK(peak(rig.run(Stereo(4800)).l) < 1.0e-5);
}

TEST_CASE("reverb: a minute at the extremes") {
    for (const double size : {0.0, 100.0}) {
        Rig rig("reverb", wet({{"decay", 60}, {"size", size}, {"mod_depth", 100}, {"mod_rate", 5}, {"early", 100}}));
        double middle = 0.0, end = 0.0, loudest = 0.0;
        for (int second = 0; second < 60; ++second) {
            const auto out = rig.run(stereoNoise(1.0, 48000, static_cast<std::uint32_t>(second + 1)));
            REQUIRE(allFinite(out.l));
            loudest = std::max({loudest, peak(out.l), peak(out.r)});
            if (second == 40) middle = rms(out.l);
            end = rms(out.l);
        }
        INFO("size " << size);
        CHECK(toDecibel(end / middle) < 1.0);
        CHECK(loudest < 8.0);
        // Then the room changes all the time while it rings.
        double afterwards = 0.0;
        for (int i = 0; i < 100; ++i) {
            rig.set("size", (i * 37) % 101);
            afterwards = std::max(afterwards, peak(rig.run(Stereo(4800)).l));
        }
        CHECK(afterwards < 1.5 * loudest);
    }
}
