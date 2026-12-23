#pragma once
// Oscillators without audible aliasing, for one note at a time.
//
// The waves are computed naively and then repaired: around every jump the difference between a sharp
// and a band-limited step (BlepTable) is added, and around every corner its integral. That works for any
// pitch, pulse width and hard sync, and costs next to nothing for low notes, where jumps are rare.
//
//     osc.configure(Wave::saw, 7, random);  osc.start(random, 1.0f);
//     every kTick frames:  osc.setDetune(...); osc.setSpread(...); osc.setPitch(hz / sampleRate); osc.setWidth(...);
//     every stretch:       osc.render(n, buffer);  use buffer.left[0..n) and buffer.right[0..n);  buffer.drop(n);
#include "devices/analog/Common.h"
#include "dsp/Oscillator.h"

#include <array>
#include <cstdint>

namespace bitlody::analog {

// Shape of band-limited steps and corners at 128 positions between two frames.
class BlepTable {
public:
    static constexpr int kHalf = 16;            // frames that a correction reaches to each side
    static constexpr int kTaps = 2 * kHalf;
    static constexpr int kPhases = 128;

    // Built on first use: call it once on a normal thread, e.g. in a constructor.
    static const BlepTable& get();

    // Correction for a step of height 1 (or a corner that adds 1 per frame to the slope) that lies
    // `row / kPhases` frames before frame kHalf of the returned kTaps values.
    const float* step(int row) const noexcept { return steps_[static_cast<std::size_t>(row)].data(); }
    const float* corner(int row) const noexcept { return corners_[static_cast<std::size_t>(row)].data(); }

private:
    BlepTable();
    using Rows = std::array<std::array<float, kTaps>, kPhases + 1>;
    Rows steps_{}, corners_{};
};

// Sound of one oscillator that is still being repaired. Waves are written kHalf frames ahead, so the
// frames at the front are always final.
struct WaveBuffer {
    static constexpr int kSize = kTick + BlepTable::kTaps;
    std::array<float, kSize> left{}, right{};   // right is only used in stereo

    void clear() noexcept { left.fill(0.0f); right.fill(0.0f); }
    void drop(int frames) noexcept;             // removes frames from the front
};

enum class Wave { saw, pulse, triangle, sine, supersaw };

// Moments within a stretch when a cycle of the leading oscillator begins, for hard sync.
struct SyncPoints {
    struct Point { int frame; float elapsed; };     // `elapsed` frames (0..1) before `frame`
    std::array<Point, kTick> at;
    int count = 0;
};

// Up to seven copies of a wave, slightly out of tune and spread over the stereo field. A supersaw is
// seven saws per copy.
class UnisonOscillator {
public:
    static constexpr int kMaxUnison = 7;
    static constexpr int kSawsPerSupersaw = 7;
    static constexpr int kMaxPartials = kMaxUnison * kSawsPerSupersaw;
    using SyncList = std::array<SyncPoints, kMaxUnison>;

    // Partials that are new get a random phase, the others go on.
    void configure(Wave wave, int unison, dsp::Random& random) noexcept;
    // Start phases: 0 = all together at the start of the wave, 1 = anywhere.
    void start(dsp::Random& random, float randomness) noexcept;

    // cents: distance of the outermost copies from the centre; superDetune 0..1: width of the supersaw.
    void setDetune(float cents, float superDetune) noexcept;
    void setSpread(float spread) noexcept;                  // 0 mono .. 1 wide
    void setPitch(float cyclesPerFrame) noexcept;
    void setWidth(float width, int frames) noexcept;        // of the pulse, reached after `frames`; only as fast as the wave allows
    void snapWidth(float width) noexcept { width_ = width; widthStep_ = 0.0f; }

    bool stereo() const noexcept { return stereo_; }
    // Where the copies start a new cycle during the next n frames; call before render().
    void cycleStarts(int n, SyncList& out) const noexcept;
    void render(int n, WaveBuffer& out, bool stereo, const SyncList* sync = nullptr) noexcept;
    void skip(int n) noexcept;                              // moves on, or back for n < 0, without making sound

private:
    Wave wave_ = Wave::saw;
    int unison_ = 1, perCopy_ = 1, count_ = 1;
    float width_ = 0.5f, widthStep_ = 0.0f, cyclesPerFrame_ = 0.0f;
    float cents_ = -1.0f, superDetune_ = -1.0f, spread_ = -1.0f;    // -1: has to be computed again
    bool stereo_ = false;
    std::array<std::uint32_t, kMaxPartials> phase_{}, step_{};
    std::array<float, kMaxPartials> ratio_{}, left_{}, right_{};
};

}  // namespace bitlody::analog
