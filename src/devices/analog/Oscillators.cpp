#include "devices/analog/Oscillators.h"

#include "devices/analog/Simd.h"

#include <numbers>
#include <vector>

namespace bitlody::analog {

namespace {

constexpr double kTurnD = 4294967296.0;                     // a full cycle: phases are 32-bit integers and wrap by themselves
constexpr std::uint64_t kTurn = std::uint64_t{1} << 32;
constexpr std::uint32_t kHalfTurn = 0x80000000u, kQuarterTurn = 0x40000000u;

inline std::uint32_t toTurns(double cycles) noexcept { return static_cast<std::uint32_t>(static_cast<std::int64_t>(cycles * kTurnD)); }

double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) {
        term *= x / (2.0 * k);
        sum += term * term;
    }
    return sum;
}

// Calls fn(frame, elapsed) whenever the phase completes a turn within the next `frames` frames.
template <class Fn>
inline void forEachTurn(std::uint32_t phase, std::uint32_t step, int frames, Fn&& fn) noexcept {
    std::uint64_t at = phase;
    int frame = 0;
    while (at + std::uint64_t{step} * static_cast<std::uint64_t>(frames - frame) >= kTurn) {
        const std::uint64_t n = (kTurn - at + step - 1) / step;
        frame += static_cast<int>(n);
        at = at + step * n - kTurn;
        fn(frame, static_cast<float>(at) / static_cast<float>(step));
    }
}

// Where the sound of a partial goes.
struct Sink {
    WaveBuffer& out;
    const BlepTable& table;
    float left, right;
    bool stereo;

    void step(int frame, float elapsed, float height) const noexcept { repair(&BlepTable::step, frame, elapsed, height); }
    void corner(int frame, float elapsed, float bend) const noexcept { repair(&BlepTable::corner, frame, elapsed, bend); }

private:
    template <class Row>
    void repair(Row row, int frame, float elapsed, float amount) const noexcept {
        const float at = elapsed * static_cast<float>(BlepTable::kPhases);
        const int index = std::min(static_cast<int>(at), BlepTable::kPhases - 1);
        const float* a = (table.*row)(index);
        const float* b = (table.*row)(index + 1);
        const F4 blend = F4::all(at - static_cast<float>(index)), gl = F4::all(left * amount), gr = F4::all(right * amount);
        float* l = out.left.data() + frame;
        float* r = out.right.data() + frame;
        for (int k = 0; k < BlepTable::kTaps; k += 4) {
            const F4 low = F4::load(a + k), v = mulAdd(F4::load(b + k) - low, blend, low);
            mulAdd(v, gl, F4::load(l + k)).store(l + k);
            if (stereo) mulAdd(v, gr, F4::load(r + k)).store(r + k);
        }
    }
};

// A place in the cycle that needs repair: a jump of `height`, or a corner where the slope changes by `bend`.
struct Kink {
    std::uint32_t offset;       // the kink is where phase + offset completes a turn
    float height, bend;
};

// Each wave: `offset` turns a phase into the argument of value(), a number in -1..1 that grows steadily.
struct Saw {
    static constexpr std::uint32_t kOffset = kHalfTurn;
    static F4 value(F4 x) noexcept { return x; }
    static std::array<Kink, 1> kinks(float) noexcept { return {{{0u, -2.0f, 0.0f}}}; }
    static float slope(std::uint32_t, float cycles) noexcept { return 2.0f * cycles; }
};
struct Triangle {               // starts at zero and rises, like the sine
    static constexpr std::uint32_t kOffset = kQuarterTurn;
    static F4 value(F4 x) noexcept { return mulAdd(x.abs(), F4::all(2.0f), F4::all(-1.0f)); }
    static std::array<Kink, 2> kinks(float cycles) noexcept { return {{{kQuarterTurn, 0.0f, 8.0f * cycles}, {kQuarterTurn + kHalfTurn, 0.0f, -8.0f * cycles}}}; }
    static float slope(std::uint32_t phase, float cycles) noexcept { return phase + kQuarterTurn < kHalfTurn ? 4.0f * cycles : -4.0f * cycles; }
};
struct Sine {
    static constexpr std::uint32_t kOffset = 0u;
    static F4 value(F4 x) noexcept {
        const F4 half = F4::all(0.5f), t = half - (x.abs() - half).abs(), tt = t * t;       // folded into the first quarter
        const F4 p = mulAdd(mulAdd(mulAdd(F4::all(-0.5546361999f), tt, F4::all(2.541899029f)), tt, F4::all(-5.167142797f)), tt, F4::all(3.141582022f));
        return (p * t).withSignOf(x);
    }
    static std::array<Kink, 0> kinks(float) noexcept { return {}; }
    static float slope(std::uint32_t phase, float cycles) noexcept {
        return 2.0f * std::numbers::pi_v<float> * cycles * std::cos(static_cast<float>(phase) * static_cast<float>(2.0 * std::numbers::pi / kTurnD));
    }
};

template <class Shape>
inline void fill(std::uint32_t phase, std::uint32_t step, int from, int count, const Sink& sink) noexcept {
    float* l = sink.out.left.data() + BlepTable::kHalf + from;
    float* r = sink.out.right.data() + BlepTable::kHalf + from;
    const F4 gl = F4::all(sink.left), gr = F4::all(sink.right);
    U4 p = U4::ramp(phase + Shape::kOffset, step);
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        const F4 x = Shape::value(p.bipolar());
        mulAdd(x, gl, F4::load(l + i)).store(l + i);
        if (sink.stereo) mulAdd(x, gr, F4::load(r + i)).store(r + i);
        p.advance(4u * step);
    }
    if (i == count) return;
    float rest[4];
    Shape::value(p.bipolar()).store(rest);
    for (int k = 0; i < count; ++i, ++k) {
        l[i] += sink.left * rest[k];
        if (sink.stereo) r[i] += sink.right * rest[k];
    }
}

template <class Shape>
inline float valueAt(std::uint32_t phase) noexcept {
    float x[4];
    Shape::value(U4::ramp(phase + Shape::kOffset, 0u).bipolar()).store(x);
    return x[0];
}

// Adds one partial for n frames, starting at `phase`. With `sync` the wave starts again at the phase
// restart(point) at each of the points.
template <class Shape, class Restart>
inline void addPartial(std::uint32_t phase, std::uint32_t step, int n, const SyncPoints* sync, const Sink& sink, Restart&& restart) noexcept {
    const float cycles = static_cast<float>(step) * static_cast<float>(1.0 / kTurnD);
    const auto kinks = Shape::kinks(cycles);
    const auto run = [&](int from, int count, int repairs) {
        fill<Shape>(phase, step, from, count, sink);
        for (const Kink& k : kinks)
            forEachTurn(phase + k.offset, step, repairs, [&](int frame, float elapsed) {
                if (k.height != 0.0f) sink.step(from + frame, elapsed, k.height);
                else sink.corner(from + frame, elapsed, k.bend);
            });
    };
    int from = 0;
    for (int s = 0; sync && s < sync->count; ++s) {
        const SyncPoints::Point& point = sync->at[static_cast<std::size_t>(s)];
        const int count = point.frame - from;
        run(from, count, count - 1);
        // The last bit of the old cycle, from its last frame to the restart.
        phase += step * static_cast<std::uint32_t>(count - 1);
        const auto rest = static_cast<std::uint32_t>(static_cast<double>(step) * (1.0 - point.elapsed));
        for (const Kink& k : kinks)
            if (const std::uint64_t end = std::uint64_t{phase + k.offset} + rest; end >= kTurn) {
                const float elapsed = std::min(1.0f, static_cast<float>(end - kTurn) / static_cast<float>(step) + point.elapsed);
                if (k.height != 0.0f) sink.step(point.frame, elapsed, k.height);
                else sink.corner(point.frame, elapsed, k.bend);
            }
        const std::uint32_t old = phase + rest, fresh = restart(point);
        sink.step(point.frame, point.elapsed, valueAt<Shape>(fresh) - valueAt<Shape>(old));
        if (const float bend = Shape::slope(fresh, cycles) - Shape::slope(old, cycles); bend != 0.0f) sink.corner(point.frame, point.elapsed, bend);
        phase = fresh + static_cast<std::uint32_t>(static_cast<double>(step) * point.elapsed);
        from = point.frame;
    }
    if (from < n) run(from, n - from, n - from);
}

// Detune and position of the copies: uneven distances, so that the beating never repeats exactly.
inline float copyPosition(int i, int count) noexcept {
    if (count < 2) return 0.0f;
    const float u = 2.0f * static_cast<float>(i) / static_cast<float>(count - 1) - 1.0f;
    return u * (0.75f + 0.25f * std::abs(u));
}

// The seven saws of the classic supersaw: relative frequency offsets at full detune (measured on a Roland
// JP-8000 by Adam Szabo) and places in the stereo field. The centre comes first.
constexpr std::array<float, UnisonOscillator::kSawsPerSupersaw> kSuperOffset = {0.0f, -0.11002313f, 0.10745242f, -0.06288439f, 0.06216538f, -0.01952356f, 0.01991221f};
constexpr std::array<float, UnisonOscillator::kSawsPerSupersaw> kSuperPan = {0.0f, -1.0f, 1.0f, 0.7f, -0.7f, -0.4f, 0.4f};
constexpr float kSuperCentre = 0.417f, kSuperSide = 0.371f;         // together as loud as a single saw

constexpr std::array<float, 5> kWaveGain = {1.0f, 0.7f, 1.1f, 1.0f, 1.0f};     // evens out the loudness of the waves

}  // namespace

// ---------------------------------------------------------------------------------------- BlepTable
BlepTable::BlepTable() {
    // A step filtered by a windowed sinc: flat to 0.42 of the sample rate, 80 dB down from 0.58 on.
    constexpr double beta = 7.86;
    const auto kernel = [&](double t) {
        const double x = t / kHalf, window = std::abs(x) >= 1.0 ? 0.0 : besselI0(beta * std::sqrt(1.0 - x * x)) / besselI0(beta);
        return window * (std::abs(t) < 1.0e-9 ? 1.0 : std::sin(std::numbers::pi * t) / (std::numbers::pi * t));
    };
    constexpr int kPoints = kTaps * kPhases, kCentre = kHalf * kPhases;
    constexpr double d = 1.0 / kPhases;
    std::vector<double> step(kPoints + 1, 0.0), corner(kPoints + 1, 0.0);
    for (int i = 0; i < kPoints; ++i) {
        const double t = i * d - kHalf;
        step[static_cast<std::size_t>(i) + 1] = step[static_cast<std::size_t>(i)] + d / 6.0 * (kernel(t) + 4.0 * kernel(t + 0.5 * d) + kernel(t + d));
    }
    const double total = step.back();
    for (double& s : step) s /= total;
    for (int i = 0; i < kPoints; ++i) {
        const double ideal = i >= kCentre ? 1.0 : 0.0;
        corner[static_cast<std::size_t>(i) + 1] = corner[static_cast<std::size_t>(i)] + d * (0.5 * (step[static_cast<std::size_t>(i)] + step[static_cast<std::size_t>(i) + 1]) - ideal);
    }
    for (int row = 0; row <= kPhases; ++row)
        for (int tap = 0; tap < kTaps; ++tap) {
            const auto point = static_cast<std::size_t>(tap * kPhases + row);
            steps_[static_cast<std::size_t>(row)][static_cast<std::size_t>(tap)] = static_cast<float>(step[point] - (tap >= kHalf ? 1.0 : 0.0));
            corners_[static_cast<std::size_t>(row)][static_cast<std::size_t>(tap)] = static_cast<float>(corner[point]);
        }
}

const BlepTable& BlepTable::get() {
    static const BlepTable table;
    return table;
}

void WaveBuffer::drop(int frames) noexcept {
    for (auto* side : {&left, &right}) {
        std::copy(side->begin() + frames, side->end(), side->begin());
        std::fill(side->end() - frames, side->end(), 0.0f);
    }
}

// --------------------------------------------------------------------------------- UnisonOscillator
void UnisonOscillator::configure(Wave wave, int unison, dsp::Random& random) noexcept {
    const int old = count_;
    wave_ = wave;
    unison_ = std::clamp(unison, 1, kMaxUnison);
    perCopy_ = wave == Wave::supersaw ? kSawsPerSupersaw : 1;
    count_ = unison_ * perCopy_;
    for (int i = old; i < count_; ++i) phase_[static_cast<std::size_t>(i)] = random.next();
    cents_ = superDetune_ = spread_ = -1.0f;
}

void UnisonOscillator::start(dsp::Random& random, float randomness) noexcept {
    for (int i = 0; i < count_; ++i) phase_[static_cast<std::size_t>(i)] = toTurns(static_cast<double>(random.unit()) * randomness);
}

void UnisonOscillator::setDetune(float cents, float superDetune) noexcept {
    if (cents == cents_ && superDetune == superDetune_) return;
    cents_ = cents;
    superDetune_ = superDetune;
    for (int copy = 0; copy < unison_; ++copy) {
        const float ratio = std::exp2(copyPosition(copy, unison_) * cents / 1200.0f);
        for (int s = 0; s < perCopy_; ++s)
            ratio_[static_cast<std::size_t>(copy * perCopy_ + s)] = perCopy_ == 1 ? ratio : ratio * (1.0f + kSuperOffset[static_cast<std::size_t>(s)] * superDetune);
    }
}

void UnisonOscillator::setSpread(float spread) noexcept {
    if (spread == spread_) return;
    spread_ = spread;
    stereo_ = spread > 0.0f && count_ > 1;
    const float gain = kWaveGain[static_cast<std::size_t>(wave_)] / std::sqrt(static_cast<float>(unison_));
    for (int copy = 0; copy < unison_; ++copy) {
        // Neighbouring pairs swap sides, so that both sides get sharp and flat copies.
        const float side = std::min(copy, unison_ - 1 - copy) % 2 == 0 ? copyPosition(copy, unison_) : -copyPosition(copy, unison_);
        for (int s = 0; s < perCopy_; ++s) {
            float pan = side, level = gain;
            if (perCopy_ > 1) {
                pan = unison_ > 1 ? 0.6f * (side + kSuperPan[static_cast<std::size_t>(s)]) : kSuperPan[static_cast<std::size_t>(s)];
                level *= s == 0 ? kSuperCentre : kSuperSide;
            }
            const float angle = (std::clamp(pan * spread, -1.0f, 1.0f) + 1.0f) * 0.25f * std::numbers::pi_v<float>;
            const auto i = static_cast<std::size_t>(copy * perCopy_ + s);
            left_[i] = stereo_ ? level * std::numbers::sqrt2_v<float> * std::cos(angle) : level;
            right_[i] = stereo_ ? level * std::numbers::sqrt2_v<float> * std::sin(angle) : level;
        }
    }
}

void UnisonOscillator::setPitch(float cyclesPerFrame) noexcept {
    cyclesPerFrame_ = std::clamp(cyclesPerFrame, 1.0e-6f, 0.45f);
    for (int i = 0; i < count_; ++i) {
        const float cycles = std::min(cyclesPerFrame_ * ratio_[static_cast<std::size_t>(i)], 0.45f);
        step_[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(static_cast<std::int32_t>(cycles * static_cast<float>(kTurnD)));
    }
}

void UnisonOscillator::setWidth(float width, int frames) noexcept {
    // The pulse is made of two saws; the second one must not be pushed backwards when the width moves.
    const float limit = 0.5f * cyclesPerFrame_;
    widthStep_ = std::clamp((width - width_) / static_cast<float>(frames), -limit, limit);
}

void UnisonOscillator::cycleStarts(int n, SyncList& out) const noexcept {
    for (int copy = 0; copy < unison_; ++copy) {
        SyncPoints& points = out[static_cast<std::size_t>(copy)];
        points.count = 0;
        const auto i = static_cast<std::size_t>(copy * perCopy_);
        forEachTurn(phase_[i], step_[i], n, [&](int frame, float elapsed) { points.at[static_cast<std::size_t>(points.count++)] = {frame, elapsed}; });
    }
}

void UnisonOscillator::render(int n, WaveBuffer& out, bool stereo, const SyncList* sync) noexcept {
    const BlepTable& table = BlepTable::get();
    const auto fromStart = [](const SyncPoints::Point&) { return 0u; };
    for (int p = 0; p < count_; ++p) {
        const auto i = static_cast<std::size_t>(p);
        const SyncPoints* points = sync ? &(*sync)[static_cast<std::size_t>(p / perCopy_)] : nullptr;
        const Sink sink{out, table, left_[i], right_[i], stereo};
        switch (wave_) {
            case Wave::saw:
            case Wave::supersaw: addPartial<Saw>(phase_[i], step_[i], n, points, sink, fromStart); break;
            case Wave::triangle: addPartial<Triangle>(phase_[i], step_[i], n, points, sink, fromStart); break;
            case Wave::sine: addPartial<Sine>(phase_[i], step_[i], n, points, sink, fromStart); break;
            case Wave::pulse: {
                // The difference of two saws, one behind the other by the pulse width: free of DC at any width.
                const Sink inverted{out, table, -left_[i], -right_[i], stereo};
                addPartial<Saw>(phase_[i], step_[i], n, points, inverted, fromStart);
                addPartial<Saw>(phase_[i] - toTurns(width_), step_[i] - toTurns(widthStep_), n, points, sink, [this](const SyncPoints::Point& at) {
                    return 0u - toTurns(static_cast<double>(width_) + static_cast<double>(widthStep_) * (at.frame - static_cast<double>(at.elapsed)));
                });
                break;
            }
        }
        // Synchronised partials continue from the last restart.
        const SyncPoints::Point* last = points && points->count > 0 ? &points->at[static_cast<std::size_t>(points->count - 1)] : nullptr;
        if (last) phase_[i] = static_cast<std::uint32_t>(static_cast<double>(step_[i]) * last->elapsed) + step_[i] * static_cast<std::uint32_t>(n - last->frame);
        else phase_[i] += step_[i] * static_cast<std::uint32_t>(n);
    }
    width_ += widthStep_ * static_cast<float>(n);
}

void UnisonOscillator::skip(int n) noexcept {
    for (int i = 0; i < count_; ++i) phase_[static_cast<std::size_t>(i)] += step_[static_cast<std::size_t>(i)] * static_cast<std::uint32_t>(n);
    width_ += widthStep_ * static_cast<float>(n);
}

}  // namespace bitlody::analog
