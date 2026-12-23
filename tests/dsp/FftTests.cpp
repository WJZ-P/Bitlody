#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include "dsp/Fft.h"
#include "dsp/Oscillator.h"

#include <catch_amalgamated.hpp>

#include <cmath>
#include <numbers>
#include <vector>

using namespace bitlody;

namespace {

std::vector<float> sine(int size, double cyclesPerFrame, double amplitude, double phase = 0.0) {
    std::vector<float> x(static_cast<std::size_t>(size));
    for (int i = 0; i < size; ++i)
        x[static_cast<std::size_t>(i)] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * cyclesPerFrame * i / size + phase));
    return x;
}

}  // namespace

TEST_CASE("the transform agrees with the definition of the DFT for every size") {
    dsp::Random random(7);
    for (int size = 4; size <= 1024; size *= 2) {
        dsp::Fft fft(size);
        REQUIRE(fft.size() == size);
        REQUIRE(fft.bins() == size / 2 + 1);
        std::vector<float> x(static_cast<std::size_t>(size)), re(static_cast<std::size_t>(fft.bins())), im(re);
        for (auto& v : x) v = random.bipolar();
        fft.transform(x.data(), re.data(), im.data());

        double worst = 0.0;
        for (int k = 0; k < fft.bins(); ++k) {
            double r = 0.0, i = 0.0;
            for (int n = 0; n < size; ++n) {
                const double angle = -2.0 * std::numbers::pi * k * n / size;
                r += x[static_cast<std::size_t>(n)] * std::cos(angle);
                i += x[static_cast<std::size_t>(n)] * std::sin(angle);
            }
            worst = std::max({worst, std::abs(r - re[static_cast<std::size_t>(k)]), std::abs(i - im[static_cast<std::size_t>(k)])});
        }
        INFO("size " << size);
        CHECK(worst < 2.0e-6 * size);
    }
}

TEST_CASE("large transforms keep the energy of the signal") {
    dsp::Random random(3);
    dsp::Fft fft(1 << 17);
    std::vector<float> x(static_cast<std::size_t>(fft.size())), re(static_cast<std::size_t>(fft.bins())), im(re);
    double time = 0.0, frequency = 0.0;
    for (auto& v : x) {
        v = random.bipolar();
        time += static_cast<double>(v) * v;
    }
    fft.transform(x.data(), re.data(), im.data());
    for (int k = 0; k < fft.bins(); ++k) {
        const auto i = static_cast<std::size_t>(k);
        const double e = static_cast<double>(re[i]) * re[i] + static_cast<double>(im[i]) * im[i];
        frequency += k == 0 || k == fft.size() / 2 ? e : 2.0 * e;
    }
    CHECK(frequency / fft.size() == Catch::Approx(time).epsilon(1.0e-5));
}

TEST_CASE("sizes that are not a power of two are rounded up") {
    CHECK(dsp::Fft(1000).size() == 1024);
    CHECK(dsp::Fft(0).size() == dsp::Fft::kMinSize);
    CHECK(dsp::Fft(-5).size() == dsp::Fft::kMinSize);
    CHECK(dsp::Fft(2048).binHz(48000.0) == Catch::Approx(23.4375));
}

TEST_CASE("the spectrum reads amplitudes") {
    dsp::Fft fft(2048);
    std::vector<float> level(static_cast<std::size_t>(fft.bins()));

    fft.spectrum(sine(2048, 100.0, 0.5, 0.3).data(), level.data());
    CHECK(level[100] == Catch::Approx(0.5).epsilon(0.001));
    CHECK(level[300] < 1.0e-5f);

    fft.spectrum(sine(2048, 100.5, 0.5).data(), level.data());
    const double between = 20.0 * std::log10(static_cast<double>(level[100]) / 0.5);
    CHECK(between == Catch::Approx(-1.42).margin(0.05));

    const std::vector<float> constant(2048, 0.25f);
    fft.spectrum(constant.data(), level.data());
    CHECK(level[0] == Catch::Approx(0.25).epsilon(0.001));

    std::vector<float> nyquist(2048);
    for (std::size_t i = 0; i < nyquist.size(); ++i) nyquist[i] = i % 2 == 0 ? 0.75f : -0.75f;
    fft.spectrum(nyquist.data(), level.data());
    CHECK(level[1024] == Catch::Approx(0.75).epsilon(0.001));
}

TEST_CASE("Hann windows of half overlapping frames add up to one") {
    const auto w = dsp::hannWindow(256);
    REQUIRE(w.size() == 256);
    CHECK(w[0] == 0.0f);
    CHECK(w[128] == Catch::Approx(1.0));
    for (std::size_t i = 0; i < 128; ++i) CHECK(w[i] + w[i + 128] == Catch::Approx(1.0).margin(1.0e-6));
    CHECK(dsp::hannWindow(0).empty());
}

TEST_CASE("a prepared transform never touches the heap") {
    for (const int size : {1024, 1 << 16}) {
        dsp::Fft fft(size);
        const auto x = sine(size, 10.0, 1.0);
        std::vector<float> out(static_cast<std::size_t>(fft.bins()));
        const testing::NoAllocScope guard;
        fft.spectrum(x.data(), out.data());
        CHECK(guard.count() == 0);
    }
}
