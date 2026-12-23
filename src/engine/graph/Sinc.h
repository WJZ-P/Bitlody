#pragma once
// Band-limited interpolation: plays audio at any speed without audible aliasing. Windowed sinc with
// about -95 dB of stop band, flat to 0.88 of the lower Nyquist frequency.
#include <cstdint>
#include <vector>

namespace bitlody::engine {

class SincKernel {
public:
    static constexpr int kMaxTaps = 384;

    // The kernel for reading `speed` source frames per output frame. Built at the first use, so ask for it
    // on a normal thread and hand the reference (valid for ever) to the audio thread.
    static const SincKernel& forSpeed(double speed);

    int taps() const noexcept { return taps_; }

    // Weights for a position `fraction` (0..1) behind a source frame: weights[k] belongs to the source
    // frame at distance k - taps/2 + 1. `out` holds kMaxTaps values.
    void weights(double fraction, float* out) const noexcept;

    // Sum of weights * source around frame `index`. Outside of [0, size) the source is silent.
    float apply(const float* weights, const float* source, std::int64_t size, std::int64_t index) const noexcept;

private:
    SincKernel(int taps, double cutoff);
    static constexpr int kPhases = 512;
    int taps_;
    std::vector<float> table_;      // (kPhases + 1) rows of taps_ weights
};

}  // namespace bitlody::engine
