#pragma once
// The equaliser as mathematics: from the parameters of an "eq" device to its frequency response. The
// processor is built from the same coefficients, so a curve drawn with these functions is exactly
// what is heard:
//
//     const EqSettings eq = eqSettings(device.params);
//     const std::vector<double> db = eqResponseDb(eq, frequencies, sampleRate);
//
// The filters keep the shape of their analog models up to the highest frequencies instead of being
// squeezed below half the sample rate, as the usual bilinear designs are: the poles are mapped exactly
// and the zeros are chosen so that the magnitude is right at 0 Hz and at two points around the band.
// A cut is always the exact mirror image of a boost.
#include <array>
#include <map>
#include <string>
#include <vector>

namespace bitlody {

// In the order of the "b1_type" parameter.
enum class EqType { bell, lowShelf, highShelf, lowCut, highCut, notch, band };
inline constexpr int kEqBands = 8;

struct EqBand {
    bool on = false;
    EqType type = EqType::bell;
    double freq = 1000.0;           // Hz
    double gain = 0.0;              // dB, bells and shelves only
    double q = 0.71;                // for cuts: the level at the cutoff, 0.71 = flat, higher = resonant
    int slope = 12;                 // dB per octave of cuts: 12, 24 or 48
    bool operator==(const EqBand&) const = default;
};

struct EqSettings {
    std::array<EqBand, kEqBands> bands;
    double output = 0.0;            // dB
    bool autoGain = false;          // compensate the change in loudness
};

// Reads the parameters of a device ("b1_on", "b1_type", "b1_freq", "b1_gain", "b1_q", "b1_slope" ... "b8_slope",
// "output", "auto_gain"). Missing ones are taken as off or neutral.
EqSettings eqSettings(const std::map<std::string, double>& params);

// Response of one band in dB, whether it is on or not.
double eqBandDb(const EqBand& band, double hz, double sampleRate) noexcept;
// Response of the whole device in dB, including output gain and auto gain.
double eqResponseDb(const EqSettings& settings, double hz, double sampleRate) noexcept;
std::vector<double> eqResponseDb(const EqSettings& settings, const std::vector<double>& hz, double sampleRate);
// What auto gain adds, in dB: keeps the level of music (equal power per octave) the same.
double eqAutoGainDb(const EqSettings& settings, double sampleRate) noexcept;

// ------------------------------------------------------------------------------- for the processor
// |P|^2 of a second order polynomial on the unit circle, with p = sin^2(w / 2):
// dc * (1 - p) + nyquist * p + middle * 4p(1 - p)
struct EqPower {
    double dc = 1.0, nyquist = 1.0, middle = 0.0;
    double at(double p) const noexcept { return dc * (1.0 - p) + nyquist * p + middle * 4.0 * p * (1.0 - p); }
};
// One second order section, to be run as a state variable filter with g = "tan" of the frequency and
// k = damping, whose outputs are mixed with the last three.
struct EqSection {
    EqPower zeros, poles;
    double g = 1.0, k = 1.0;
    double high = 1.0, band = 1.0, low = 1.0;
};
inline constexpr int kEqMaxSections = 4;
// Fills `sections` and returns how many the band needs.
int designEqBand(const EqBand& band, double sampleRate, std::array<EqSection, kEqMaxSections>& sections) noexcept;

}  // namespace bitlody
