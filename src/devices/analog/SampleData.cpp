#include "devices/analog/SampleData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace bitlody::analog {

namespace {

double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) {
        term *= x / (2.0 * k);
        sum += term * term;
    }
    return sum;
}
double kaiser(double x, double beta) { return std::abs(x) >= 1.0 ? 0.0 : besselI0(beta * std::sqrt(1.0 - x * x)) / besselI0(beta); }
double sinc(double x) { return std::abs(x) < 1.0e-9 ? 1.0 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x); }

// Halves the sample rate. The filter is flat up to 0.44 of the new rate and 80 dB down from 0.56 on. It is a
// half-band filter: apart from the centre only frames at odd distances count, so those are lined up first.
std::vector<float> halve(const float* in, std::int64_t frames) {
    constexpr int kSide = 24;           // coefficients on each side of the centre
    static const std::array<float, 2 * kSide> kernel = [] {
        std::array<double, 2 * kSide> h{};
        double sum = 0.0;
        for (int i = 0; i < 2 * kSide; ++i) {
            const double x = 2.0 * (i - kSide) + 1.0;
            h[static_cast<std::size_t>(i)] = sinc(0.5 * x) * kaiser(x / (2.0 * kSide), 8.0);
            sum += h[static_cast<std::size_t>(i)];
        }
        std::array<float, 2 * kSide> out{};
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<float>(0.5 * h[i] / sum);
        return out;
    }();
    const auto size = static_cast<std::size_t>((frames + 1) / 2);
    std::vector<float> odd(size + 2 * kSide, 0.0f), out(size);
    for (std::int64_t i = 0; 2 * i + 1 < frames; ++i) odd[static_cast<std::size_t>(i + kSide)] = in[2 * i + 1];
    for (std::size_t n = 0; n < size; ++n) out[n] = 0.5f * in[2 * n] + convolve(kernel.data(), kernel.data(), 0.0f, odd.data() + n, 2 * kSide);
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------------------- SincTable
SincTable::SincTable() {
    constexpr double kHalfTransition = 0.078;   // width of the filter slope to each side, relative to the sample rate
    rows_.resize(static_cast<std::size_t>(kKernels * (kPhases + 1) * kTaps));
    float* out = rows_.data();
    for (int kernel = 0; kernel < kKernels; ++kernel) {
        // What the slope lets through beyond half the output rate folds back above 0.4 of it, where nobody hears it.
        const double cutoff = kernel == 0 ? 1.0 : 2.0 * (0.6 / kMaxSpeed[static_cast<std::size_t>(kernel)] - kHalfTransition);
        for (int phase = 0; phase <= kPhases; ++phase) {
            std::array<double, kTaps> w{};
            double sum = 0.0;
            for (int t = 0; t < kTaps; ++t) {
                const double x = t - kBefore - static_cast<double>(phase) / kPhases;
                w[static_cast<std::size_t>(t)] = cutoff * sinc(cutoff * x) * kaiser(x / (kTaps / 2), 7.86);
                sum += w[static_cast<std::size_t>(t)];
            }
            for (const double v : w) *out++ = static_cast<float>(v / sum);
        }
    }
}

const SincTable& SincTable::get() {
    static const SincTable table;
    return table;
}

// --------------------------------------------------------------------------------------- SampleData
std::shared_ptr<const SampleData> SampleData::build(AudioDataPtr audio, bool reversed, int copies) {
    if (!audio || audio->numChannels() == 0 || audio->frames() == 0 || !(audio->sampleRate > 0.0)) return nullptr;
    auto data = std::make_shared<SampleData>();
    data->source_ = data->recording_ = std::move(audio);
    data->reversed_ = reversed;
    data->addLevels(reversed, copies);
    return data;
}

std::shared_ptr<const SampleData> SampleData::derive(AudioData frames, const SampleData& parent) {
    auto data = std::make_shared<SampleData>();
    data->source_ = std::make_shared<const AudioData>(std::move(frames));
    data->recording_ = parent.recording_;
    data->reversed_ = parent.reversed_;
    data->addLevels(false, kCopies);                    // the frames of the parent already are in the right order
    return data;
}

void SampleData::addLevels(bool reversed, int copies) {
    table_ = &SincTable::get();
    stereo_ = source_->numChannels() > 1;
    const std::size_t channels = stereo_ ? 2 : 1;
    Level level;
    level.frames = source_->frames();
    for (std::size_t c = 0; c < channels; ++c) {
        level.channel[c] = source_->channel(static_cast<int>(c));
        if (!reversed) continue;
        storage_.emplace_back(level.channel[c], level.channel[c] + level.frames);
        std::reverse(storage_.back().begin(), storage_.back().end());
        level.channel[c] = storage_.back().data();
    }
    levels_.push_back(level);
    for (int i = 0; i < copies && level.frames > 2 * SincTable::kTaps; ++i) {
        Level next;
        next.frames = (level.frames + 1) / 2;
        for (std::size_t c = 0; c < channels; ++c) {
            storage_.push_back(halve(level.channel[c], level.frames));
            next.channel[c] = storage_.back().data();
        }
        levels_.push_back(next);
        level = next;
    }
}

SampleData::View SampleData::viewFor(double speed) const noexcept {
    View v;
    while (speed > SincTable::kGoodSpeed && v.level + 1 < static_cast<int>(levels_.size())) {
        speed *= 0.5;
        v.scale *= 0.5;
        ++v.level;
    }
    v.kernel = SincTable::kernelFor(speed);
    return v;
}

StereoSum SampleData::read(const View& view, double position, double loop) const noexcept {
    const Level& level = levels_[static_cast<std::size_t>(view.level)];
    const double at = position * view.scale, whole = std::floor(at);
    const auto phase = static_cast<float>((at - whole) * SincTable::kPhases);
    const int row = std::min(static_cast<int>(phase), SincTable::kPhases - 1);
    const float *a = table_->row(view.kernel, row), *b = table_->row(view.kernel, row + 1);
    const float blend = phase - static_cast<float>(row);

    const std::int64_t first = static_cast<std::int64_t>(whole) - SincTable::kBefore;
    const float *left, *right;
    std::array<std::array<float, SincTable::kTaps>, 2> edge;
    if (first >= 0 && first + SincTable::kTaps <= level.frames) {
        left = level.channel[0] + first;
        right = stereo_ ? level.channel[1] + first : left;
    } else {
        const auto distance = static_cast<std::int64_t>(std::llround(loop * view.scale));
        for (int t = 0; t < SincTable::kTaps; ++t) {
            std::int64_t frame = first + t;
            if (frame < 0) frame += distance;
            else if (frame >= level.frames) frame -= distance;
            const bool inside = frame >= 0 && frame < level.frames;
            for (std::size_t c = 0; c < (stereo_ ? 2u : 1u); ++c) edge[c][static_cast<std::size_t>(t)] = inside ? level.channel[c][frame] : 0.0f;
        }
        left = edge[0].data();
        right = stereo_ ? edge[1].data() : left;
    }
    if (stereo_) return convolve(a, b, blend, left, right, SincTable::kTaps);
    const float mono = convolve(a, b, blend, left, SincTable::kTaps);
    return {mono, mono};
}

}  // namespace bitlody::analog
