#pragma once
// Short-term loudness: the last three seconds in LUFS after ITU-R BS.1770, from what the engine shows to the
// interface. That is the level of both channels and the sum of them in mono (ScopeBuffer), so the weighting of
// the frequencies is taken from the sum and applied to the level. For anything but the last decimal: an
// export or the command `analyze` measures the real thing.
#include "dsp/Realtime.h"
#include "engine/Engine.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace bitlody::ui::topbar {

class ShortTermLoudness {
public:
    ShortTermLoudness();
    void prepare(double sampleRate);                         // clears it when the rate is another one
    // Once per frame. Allocates nothing.
    void update(const ScopeBuffer& scope, const MeterReading& level) noexcept;
    // Nothing while it is silent, or as long as there is less than half a second.
    std::optional<double> lufs() const noexcept;
    void clear() noexcept;

private:
    struct Slice { double weighted = 0.0, plain = 0.0, both = 0.0, frames = 0.0; };         // sums over the frames of a tenth of a second
    static constexpr std::size_t kSlices = 30;
    struct Filter { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, s1 = 0, s2 = 0; };
    static double run(Filter& f, double x) noexcept;

    double sampleRate_ = 0.0;
    std::uint64_t seen_ = 0;
    std::vector<float> samples_;
    Filter shelf_, highPass_;
    std::array<Slice, kSlices> slices_{};
    std::size_t at_ = 0;
};

}  // namespace bitlody::ui::topbar
