#include "devices/effects/EqCurve.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody {

namespace {

double sq(double x) noexcept { return x * x; }

// s2 * s^2 + s1 * s + s0, with s in units of the band frequency.
struct Quad {
    double s2, s1, s0;
    double power(double x) const noexcept { return sq(s0 - s2 * x * x) + sq(s1 * x); }   // at x times the band frequency
};

double sinHalfSquared(double w) noexcept { return sq(std::sin(0.5 * w)); }

// The digital polynomial whose roots are exp(root of q): the same decay and pitch as the analog filter.
EqPower mapRoots(const Quad& q, double w0) noexcept {
    const double w = w0 * std::sqrt(q.s0 / q.s2), damping = q.s1 / (2.0 * std::sqrt(q.s0 * q.s2));
    const double decay = std::exp(-damping * w);
    const double swing = damping <= 1.0 ? std::cos(w * std::sqrt(1.0 - damping * damping)) : std::cosh(w * std::sqrt(damping * damping - 1.0));
    const double a1 = -2.0 * decay * swing, a2 = decay * decay;
    return {sq(1.0 + a1 + a2), sq(1.0 - a1 + a2), -4.0 * a2};
}

// The polynomial with the value `dc` at 0 Hz that passes through two more points (p, power).
EqPower through(double dc, double p1, double power1, double p2, double power2) noexcept {
    const double t1 = (power1 - dc) / p1, t2 = (power2 - dc) / p2;
    const double c2 = (t1 - t2) / (p1 - p2), c1 = t1 - c2 * p1;
    return {dc, std::max(1.0e-12, dc + c1 + c2), -0.25 * c2};
}

// Zeros that give num / den the right magnitude at 0 Hz, at the band frequency and on its lower flank.
EqPower matchZeros(const Quad& num, const Quad& den, const EqPower& poles, double w0) noexcept {
    constexpr double flank = 0.6;
    const double p1 = sinHalfSquared(w0), p2 = sinHalfSquared(flank * w0);
    return through(poles.dc * sq(num.s0 / den.s0), p1, poles.at(p1) * num.power(1.0) / den.power(1.0),
                   p2, poles.at(p2) * num.power(flank) / den.power(flank));
}

EqSection section(const EqPower& zeros, const EqPower& poles) noexcept {
    const double a = std::sqrt(poles.dc), b = std::sqrt(poles.nyquist), root = std::sqrt(a * b);
    const double za = std::sqrt(std::max(0.0, zeros.dc)), zb = std::sqrt(std::max(0.0, zeros.nyquist));
    EqSection s;
    s.zeros = zeros;
    s.poles = poles;
    s.g = std::sqrt(a / b);
    s.k = 2.0 * std::sqrt(std::max(0.0, sq(0.5 * (a + b)) + poles.middle)) / root;
    s.high = zb / b;
    s.band = 2.0 * std::sqrt(std::max(0.0, sq(0.5 * (za + zb)) + zeros.middle)) / root;
    s.low = za / a;
    return s;
}

EqSection matched(const Quad& num, const Quad& den, double w0) noexcept {
    const EqPower poles = mapRoots(den, w0);
    return section(matchZeros(num, den, poles, w0), poles);
}

EqSection inverse(const EqSection& s) noexcept { return section(s.poles, s.zeros); }

EqSection lowCut(double q, double w0) noexcept {   // double zero at 0 Hz, level q at the cutoff
    const EqPower poles = mapRoots({1.0, 1.0 / q, 1.0}, w0);
    const double p = sinHalfSquared(w0), scale = q * q * poles.at(p) / (p * p);
    EqSection s = section({0.0, scale, -0.25 * scale}, poles);
    s.band = s.low = 0.0;
    return s;
}

EqSection notch(double q, double w0) noexcept {
    // Zeros exactly on the unit circle; the poles are matched like the zeros of the other types.
    constexpr double flank = 0.6;
    const double p0 = sinHalfSquared(w0), p2 = sinHalfSquared(flank * w0);
    const EqPower zeros = {16.0 * sq(p0), 16.0 * sq(1.0 - p0), -4.0};
    const Quad num = {1.0, 0.0, 1.0}, den = {1.0, 1.0 / q, 1.0};
    const EqPower poles = through(zeros.dc, p0, sq(std::sin(w0) * w0 / q), p2, zeros.at(p2) * den.power(flank) / num.power(flank));
    EqSection s = section(zeros, poles);
    s.band = 0.0;
    return s;
}

double sectionPower(const EqSection& s, double p) noexcept { return std::max(0.0, s.zeros.at(p)) / std::max(1.0e-40, s.poles.at(p)); }

double bandPower(const std::array<EqSection, kEqMaxSections>& sections, int count, double p) noexcept {
    double power = 1.0;
    for (int i = 0; i < count; ++i) power *= sectionPower(sections[static_cast<std::size_t>(i)], p);
    return power;
}

double powerToDb(double power) noexcept { return 10.0 * std::log10(std::max(1.0e-30, power)); }
double phaseAt(double hz, double sampleRate) noexcept { return sinHalfSquared(2.0 * std::numbers::pi * std::clamp(hz / sampleRate, 0.0, 0.5)); }

}  // namespace

int designEqBand(const EqBand& band, double sampleRate, std::array<EqSection, kEqMaxSections>& out) noexcept {
    const double w0 = 2.0 * std::numbers::pi * std::clamp(band.freq, 5.0, sampleRate * 0.47) / sampleRate;
    const double q = std::clamp(band.q, 0.05, 50.0);
    const double boost = std::pow(10.0, std::abs(band.gain) / 40.0);       // square root of the gain
    const double lean = std::sqrt(boost) / q;
    int count = 1;
    switch (band.type) {
        case EqType::bell: out[0] = matched({1.0, boost / q, 1.0}, {1.0, 1.0 / (boost * q), 1.0}, w0); break;
        // Shelves are designed in the direction in which their poles are lower than their zeros.
        case EqType::lowShelf: out[0] = matched({boost, boost * lean, boost * boost}, {boost, lean, 1.0}, w0); break;
        case EqType::highShelf: out[0] = matched({1.0, lean, boost}, {boost * boost, boost * lean, boost}, w0); break;
        case EqType::notch: out[0] = notch(q, w0); break;
        case EqType::band: out[0] = matched({0.0, 1.0 / q, 0.0}, {1.0, 1.0 / q, 1.0}, w0); break;
        case EqType::lowCut:
        case EqType::highCut: {
            // Butterworth cascades; the resonance goes into the sharpest section, so that the level at
            // the cutoff is q whatever the slope.
            static constexpr double steep[3][kEqMaxSections] = {{0.7071067811865476, 0, 0, 0},
                                                                {1.3065629648763766, 0.5411961001461970, 0, 0},
                                                                {2.5629154477415062, 0.8999762231364156, 0.6013448869350453, 0.5097955791041592}};
            const int row = band.slope >= 48 ? 2 : band.slope >= 24 ? 1 : 0;
            count = 1 << row;
            for (int i = 0; i < count; ++i) {
                const double sectionQ = steep[row][i] * (i == 0 ? q * std::numbers::sqrt2 : 1.0);
                out[static_cast<std::size_t>(i)] = band.type == EqType::lowCut ? lowCut(sectionQ, w0) : matched({0.0, 0.0, 1.0}, {1.0, 1.0 / sectionQ, 1.0}, w0);
            }
            break;
        }
    }
    const bool flat = band.type == EqType::bell || band.type == EqType::lowShelf || band.type == EqType::highShelf;
    if (flat && (band.gain > 0.0) == (band.type == EqType::highShelf) && band.gain != 0.0) out[0] = inverse(out[0]);
    if (flat && band.gain == 0.0) {   // exactly, not just to 15 digits
        out[0].zeros = out[0].poles;
        out[0].high = out[0].low = 1.0;
        out[0].band = out[0].k;
    }
    return count;
}

double eqBandDb(const EqBand& band, double hz, double sampleRate) noexcept {
    std::array<EqSection, kEqMaxSections> sections;
    const int count = designEqBand(band, sampleRate, sections);
    return powerToDb(bandPower(sections, count, phaseAt(hz, sampleRate)));
}

double eqAutoGainDb(const EqSettings& settings, double sampleRate) noexcept {
    constexpr int points = 40;
    std::array<double, points> power;
    std::array<double, points> phase;
    for (int i = 0; i < points; ++i) {
        phase[static_cast<std::size_t>(i)] = phaseAt(50.0 * std::pow(320.0, i / (points - 1.0)), sampleRate);   // 50 Hz .. 16 kHz
        power[static_cast<std::size_t>(i)] = 1.0;
    }
    bool any = false;
    for (const auto& band : settings.bands) {
        if (!band.on) continue;
        any = true;
        std::array<EqSection, kEqMaxSections> sections;
        const int count = designEqBand(band, sampleRate, sections);
        for (std::size_t i = 0; i < power.size(); ++i) power[i] *= bandPower(sections, count, phase[i]);
    }
    if (!any) return 0.0;
    double sum = 0.0;
    for (const double p : power) sum += p;
    return std::clamp(-powerToDb(sum / points), -30.0, 30.0);
}

double eqResponseDb(const EqSettings& settings, double hz, double sampleRate) noexcept {
    double db = settings.output + (settings.autoGain ? eqAutoGainDb(settings, sampleRate) : 0.0);
    for (const auto& band : settings.bands)
        if (band.on) db += eqBandDb(band, hz, sampleRate);
    return db;
}

std::vector<double> eqResponseDb(const EqSettings& settings, const std::vector<double>& hz, double sampleRate) {
    std::vector<double> db(hz.size(), settings.output + (settings.autoGain ? eqAutoGainDb(settings, sampleRate) : 0.0));
    for (const auto& band : settings.bands) {
        if (!band.on) continue;
        std::array<EqSection, kEqMaxSections> sections;
        const int count = designEqBand(band, sampleRate, sections);
        for (std::size_t i = 0; i < hz.size(); ++i) db[i] += powerToDb(bandPower(sections, count, phaseAt(hz[i], sampleRate)));
    }
    return db;
}

EqSettings eqSettings(const std::map<std::string, double>& params) {
    const auto get = [&](const std::string& id, double fallback) {
        const auto it = params.find(id);
        return it == params.end() ? fallback : it->second;
    };
    EqSettings s;
    for (int i = 0; i < kEqBands; ++i) {
        const std::string prefix = "b" + std::to_string(i + 1) + "_";
        EqBand& b = s.bands[static_cast<std::size_t>(i)];
        b.on = get(prefix + "on", 0.0) >= 0.5;
        b.type = static_cast<EqType>(std::clamp(static_cast<int>(std::lround(get(prefix + "type", 0.0))), 0, static_cast<int>(EqType::band)));
        b.freq = get(prefix + "freq", b.freq);
        b.gain = get(prefix + "gain", b.gain);
        b.q = get(prefix + "q", b.q);
        b.slope = 12 << std::clamp(static_cast<int>(std::lround(get(prefix + "slope", 0.0))), 0, 2);
    }
    s.output = get("output", 0.0);
    s.autoGain = get("auto_gain", 0.0) >= 0.5;
    return s;
}

}  // namespace bitlody