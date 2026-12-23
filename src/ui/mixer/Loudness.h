#pragma once
// Loudness of what is playing, after ITU-R BS.1770: the last three seconds, and the whole since reset(). The engine
// offers only the mean of both channels to look at, so the caller says how much louder both together are; the exact
// value of the finished song comes from the command "analyze".
#include <array>
#include <cstdint>

namespace bitlody::ui::mixer {

class LiveLoudness {
public:
    LiveLoudness() { setSampleRate(48000.0); }

    void setSampleRate(double sampleRate);       // forgets everything when it is another one
    void reset() noexcept;

    // `width`: energy of left plus right, divided by twice the energy of their mean. 1 when both are the same, 2 when
    // they have nothing in common.
    void add(const float* mono, int frames, double width) noexcept;

    double shortTerm() const noexcept;           // LUFS; kSilenceDb when there was nothing to hear
    double integrated() const noexcept;          // pauses and quiet passages do not lower it

private:
    double weighted(double x) noexcept;
    void finishTenth() noexcept;
    static constexpr int kBins = 800;            // 0.1 LU each, from -70 LUFS up
    static constexpr std::size_t kTenths = 30;   // three seconds
    double sampleRate_ = 0.0;
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, c1_ = 0, c2_ = 0;   // the K weighting: a shelf and a high-pass
    double s1_ = 0, s2_ = 0, h1_ = 0, h2_ = 0;
    std::array<double, kTenths> tenths_{};       // mean energy of the last tenths of a second
    std::uint64_t count_ = 0;                    // of finished tenths
    double sum_ = 0.0;                           // of the one that is running
    int frames_ = 0, tenth_ = 4800;
    std::array<double, kBins> energy_{};         // of all blocks of 0.4 s, sorted by loudness
    std::array<std::uint32_t, kBins> blocks_{};
};

}  // namespace bitlody::ui::mixer
