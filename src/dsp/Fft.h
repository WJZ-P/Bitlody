#pragma once
// Fast Fourier transform of real signals, for spectrum displays and audio analysis.
//
//     dsp::Fft fft(4096);                         // allocates tables and work memory once
//     std::vector<float> level(static_cast<std::size_t>(fft.bins()));
//     fft.spectrum(samples, level.data());        // every frame: no allocation, no locks
//
// The object owns its work memory, so use one per thread. This is our own transform rather than
// juce::dsp::FFT because that one allocates for large sizes on Windows, and because analysis results
// should not depend on the FFT library of the platform.
#include <vector>

namespace bitlody::dsp {

// Hann window for overlapping frames (periodic: the point after the last one would be 0 again).
std::vector<float> hannWindow(int size);

class Fft {
public:
    static constexpr int kMinSize = 4, kMaxSize = 1 << 20;

    explicit Fft(int size);                                                       // a power of two; anything else is rounded up to one

    int size() const noexcept { return size_; }
    int bins() const noexcept { return size_ / 2 + 1; }                           // from 0 Hz to half the sample rate
    double binHz(double sampleRate) const noexcept { return sampleRate / size_; } // bin k lies at k * binHz

    // Discrete Fourier transform of size() samples, without window or scaling. re and im receive bins() values each.
    void transform(const float* input, float* re, float* im) noexcept;

    // Amplitude spectrum with a Hann window: a sine of amplitude a reads a when it falls on a bin and up to
    // 1.4 dB less between two bins; a constant reads its value in bin 0. `magnitudes` receives bins() values.
    void spectrum(const float* input, float* magnitudes) noexcept;

private:
    int size_ = 0;
    std::vector<float> window_;                    // Hann, scaled for spectrum()
    std::vector<float> cos_, sin_;                 // e^(-2 pi i k / size)
    std::vector<float> aRe_, aIm_, bRe_, bIm_;     // the half-size complex transform goes back and forth between a and b
    std::vector<float> windowed_, re_, im_;        // used by spectrum()
};

}  // namespace bitlody::dsp
