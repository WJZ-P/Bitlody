#include "Harness.h"
#include "devices/effects/EqCurve.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// The analog models that the equaliser promises to follow, from the audio EQ cookbook.
double analogDb(const EqBand& b, double hz) {
    using C = std::complex<double>;
    const C s(0.0, hz / b.freq);
    const double A = std::pow(10.0, b.gain / 40.0), r = std::sqrt(A) / b.q;
    C h = 1.0;
    switch (b.type) {
        case EqType::bell: h = (s * s + s * (A / b.q) + 1.0) / (s * s + s / (A * b.q) + 1.0); break;
        case EqType::lowShelf: h = A * (s * s + r * s + A) / (A * s * s + r * s + 1.0); break;
        case EqType::highShelf: h = A * (A * s * s + r * s + 1.0) / (s * s + r * s + A); break;
        case EqType::notch: h = (s * s + 1.0) / (s * s + s / b.q + 1.0); break;
        case EqType::band: h = (s / b.q) / (s * s + s / b.q + 1.0); break;
        case EqType::lowCut:
        case EqType::highCut: {
            const int order = b.slope / 6;
            for (int k = 0; k < order / 2; ++k) {
                double q = 0.5 / std::cos(std::numbers::pi * (2 * k + 1) / (2.0 * order));   // Butterworth
                if (k == order / 2 - 1) q *= b.q * std::numbers::sqrt2;                      // the sharpest one
                h *= (b.type == EqType::lowCut ? s * s : C(1.0)) / (s * s + s / q + 1.0);
            }
            break;
        }
    }
    return toDecibel(std::abs(h));
}

std::vector<double> frequencies(double from, double to, int count) {
    std::vector<double> f;
    for (int i = 0; i < count; ++i) f.push_back(from * std::pow(to / from, i / (count - 1.0)));
    return f;
}

ParamValues bandParams(int number, const EqBand& b) {
    const std::string id = "b" + std::to_string(number) + "_";
    return {{id + "on", 1}, {id + "type", static_cast<double>(b.type)}, {id + "freq", b.freq}, {id + "gain", b.gain}, {id + "q", b.q}, {id + "slope", b.slope == 48 ? 2 : b.slope == 24 ? 1 : 0}};
}

EqBand makeBand(EqType type, double freq, double gain, double q, int slope = 12) {
    EqBand b;
    b.on = true;
    b.type = type;
    b.freq = freq;
    b.gain = gain;
    b.q = q;
    b.slope = slope;
    return b;
}

}  // namespace

TEST_CASE("equaliser: the processor has exactly the response that the display draws") {
    const std::vector<EqBand> bands = {
        makeBand(EqType::bell, 1000, 9, 2), makeBand(EqType::bell, 14000, -12, 1), makeBand(EqType::bell, 40, 12, 6), makeBand(EqType::lowShelf, 200, 7, 0.71),
        makeBand(EqType::lowShelf, 2000, -15, 1), makeBand(EqType::highShelf, 6000, 10, 0.71), makeBand(EqType::highShelf, 12000, -9, 0.5), makeBand(EqType::lowCut, 120, 0, 0.71, 12),
        makeBand(EqType::lowCut, 300, 0, 2, 24), makeBand(EqType::lowCut, 80, 0, 0.71, 48), makeBand(EqType::highCut, 9000, 0, 0.71, 12), makeBand(EqType::highCut, 3000, 0, 1.5, 24),
        makeBand(EqType::highCut, 15000, 0, 0.71, 48), makeBand(EqType::notch, 5000, 0, 3), makeBand(EqType::band, 800, 0, 1)};
    for (const double rate : {44100.0, 48000.0, 96000.0})
        for (const auto& b : bands) {
            ParamValues values = bandParams(3, b);
            values["output"] = -2;
            Rig rig("eq", values, rate);
            const auto out = rig.run(impulse(static_cast<std::size_t>(rate * 1.5)));
            EqSettings settings = eqSettings(values);
            for (const double f : frequencies(20, 20000, 40)) {
                const double expected = eqResponseDb(settings, f, rate);
                if (expected < -80.0) continue;
                INFO("type " << static_cast<int>(b.type) << " freq " << b.freq << " slope " << b.slope << " rate " << rate << " at " << f);
                CHECK(responseDb(out.l, f, rate) == Catch::Approx(expected).margin(0.02));
                CHECK(responseDb(out.r, f, rate) == Catch::Approx(expected).margin(0.02));
            }
        }
}

TEST_CASE("equaliser: curves follow the analog models up to 20 kHz") {
    for (const double rate : {44100.0, 48000.0, 96000.0})
        for (const double freq : {30.0, 120.0, 1000.0, 4000.0, 8000.0, 12000.0, 16000.0, 19000.0})
            for (const double q : {0.4, 0.71, 1.5, 6.0})
                for (const double gain : {-18.0, -6.0, -1.0, 1.0, 6.0, 18.0})
                    for (const EqType type : {EqType::bell, EqType::lowShelf, EqType::highShelf, EqType::notch, EqType::lowCut, EqType::highCut}) {
                        if ((type == EqType::lowShelf || type == EqType::highShelf) && q > 1.0) continue;   // resonant shelves are not a use case
                        if (type >= EqType::lowCut && (gain != 1.0 || freq > 12000.0)) continue;             // no gain
                        const EqBand b = makeBand(type, freq, gain, q);
                        double worst = 0.0, at = 0.0;
                        for (const double f : frequencies(20, 20000, 60)) {
                            const double ideal = analogDb(b, f);
                            if (ideal < -30.0 || (type == EqType::notch && std::abs(f / freq - 1.0) < 0.1)) continue;
                            const double error = std::abs(eqBandDb(b, f, rate) - ideal);
                            if (error > worst) { worst = error; at = f; }
                        }
                        INFO("type " << static_cast<int>(type) << " freq " << freq << " gain " << gain << " q " << q << " rate " << rate << " worst at " << at);
                        // A bilinear design is off by most of the gain just below half the sample rate.
                        CHECK(worst < (rate < 48000.0 ? 1.6 : 1.3));
                        if (freq <= 8000.0 && std::abs(gain) <= 6.0 && type != EqType::highCut) CHECK(worst < (rate < 48000.0 ? 1.0 : rate < 96000.0 ? 0.85 : 0.15));
                    }
}

TEST_CASE("equaliser: cuts mirror boosts, slopes and resonance mean what they say") {
    for (const EqType type : {EqType::bell, EqType::lowShelf, EqType::highShelf})
        for (const double f : {50.0, 900.0, 7000.0, 18000.0})
            CHECK(eqBandDb(makeBand(type, 3000, 12, 0.9), f, 48000) == Catch::Approx(-eqBandDb(makeBand(type, 3000, -12, 0.9), f, 48000)).margin(1e-6));

    for (const int slope : {12, 24, 48}) {
        const EqBand cut = makeBand(EqType::lowCut, 1000, 0, 0.7071, slope);
        CHECK(eqBandDb(cut, 125, 48000) - eqBandDb(cut, 62.5, 48000) == Catch::Approx(slope).margin(0.3));
        CHECK(eqBandDb(cut, 1000, 48000) == Catch::Approx(-3.01).margin(0.05));
        CHECK(eqBandDb(makeBand(EqType::highCut, 1000, 0, 4, slope), 1000, 48000) == Catch::Approx(toDecibel(4)).margin(0.05));
        CHECK(eqBandDb(makeBand(EqType::lowCut, 1000, 0, 4, slope), 1000, 48000) == Catch::Approx(toDecibel(4)).margin(0.05));
    }
    CHECK(eqBandDb(makeBand(EqType::notch, 1000, 0, 1), 1000, 48000) < -100);
    CHECK(eqBandDb(makeBand(EqType::bell, 1000, 12, 5), 1000, 48000) == Catch::Approx(12).margin(0.01));
    CHECK(eqBandDb(makeBand(EqType::band, 1000, 0, 1), 1000, 48000) == Catch::Approx(0).margin(0.01));
}

TEST_CASE("equaliser: auto gain keeps the level of music") {
    EqSettings s;
    CHECK(eqAutoGainDb(s, 48000) == 0.0);
    s.bands[0] = makeBand(EqType::lowShelf, 20000, 6, 0.71);   // raises everything
    CHECK(eqAutoGainDb(s, 48000) == Catch::Approx(-6).margin(0.7));
    s.bands[0] = makeBand(EqType::bell, 1000, -12, 1);
    CHECK(eqAutoGainDb(s, 48000) > 0.3);

    ParamValues values = bandParams(4, makeBand(EqType::bell, 1000, 12, 0.5));
    values["auto_gain"] = 1;
    Rig rig("eq", values);
    const auto out = rig.run(impulse(48000));
    const EqSettings settings = eqSettings(values);
    CHECK(rig.device->visuals.values[0].load() == Catch::Approx(eqAutoGainDb(settings, 48000)).margin(0.001));
    CHECK(responseDb(out.l, 1000, 48000) == Catch::Approx(eqResponseDb(settings, 1000, 48000)).margin(0.02));
    const std::vector<double> several = eqResponseDb(settings, {100.0, 1000.0}, 48000);
    CHECK(several[1] == Catch::Approx(eqResponseDb(settings, 1000, 48000)));
}
