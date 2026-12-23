#include "engine/media/Peaks.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace bitlody {

WaveformPeaks::Peak WaveformPeaks::read(int channel, double startFrame, double endFrame) const noexcept {
    if (levels.empty() || levels[0].empty() || channels < 1 || !(endFrame > 0.0) || !(startFrame < static_cast<double>(frames))) return {0, 0};
    startFrame = std::max(startFrame, 0.0);
    endFrame = std::min(endFrame, static_cast<double>(frames));
    // A coarse level, so that only a few entries have to be looked at. Those at the ends reach out of the range,
    // but not by more than an eighth of it, which is too little to be seen.
    std::size_t level = 0;
    double step = kBaseFrames;
    while (level + 1 < levels.size() && step * 16.0 <= endFrame - startFrame) {
        ++level;
        step *= 2.0;
    }
    const auto& entries = levels[level];
    const auto lanes = static_cast<std::int64_t>(channels), count = static_cast<std::int64_t>(entries.size()) / lanes;
    const std::int64_t first = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::floor(startFrame / step)), 0, count - 1);
    const std::int64_t last = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::ceil(endFrame / step)) - 1, first, count - 1);
    const std::int64_t lane = std::clamp<std::int64_t>(channel, 0, lanes - 1);
    Peak out = entries[static_cast<std::size_t>(first * lanes + lane)];
    for (std::int64_t i = first + 1; i <= last; ++i) {
        const Peak& p = entries[static_cast<std::size_t>(i * lanes + lane)];
        out.low = std::min(out.low, p.low);
        out.high = std::max(out.high, p.high);
    }
    return out;
}

}  // namespace bitlody

namespace bitlody::engine {

WaveformPeaks::Peak PeakBuilder::peak(const Range& r) noexcept {
    const auto pack = [](float v) { return static_cast<std::int8_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f)); };
    return {pack(r.low), pack(r.high)};
}

void PeakBuilder::add(const float* left, const float* right, int frames) {
    const std::array<const float*, 2> in = {left, right};
    for (int done = 0; done < frames;) {
        const int n = std::min(frames - done, WaveformPeaks::kBaseFrames - inOpen_);
        for (std::size_t c = 0; c < static_cast<std::size_t>(channels_); ++c) {
            const float* x = in[c] + done;
            Range r = inOpen_ > 0 ? open_[c] : Range{1.0e30f, -1.0e30f};
            for (int i = 0; i < n; ++i) {
                r.low = std::min(r.low, x[i]);      // a NaN fails both comparisons and is left out
                r.high = std::max(r.high, x[i]);
            }
            open_[c] = r.low <= r.high ? r : Range{};
        }
        done += n;
        inOpen_ += n;
        if (inOpen_ < WaveformPeaks::kBaseFrames) break;
        for (std::size_t c = 0; c < static_cast<std::size_t>(channels_); ++c) base_.push_back(peak(open_[c]));
        inOpen_ = 0;
    }
    frames_ += frames;
}

WaveformPeaksPtr PeakBuilder::finish() const {
    auto out = std::make_shared<WaveformPeaks>();
    const auto lanes = static_cast<std::size_t>(channels_);
    out->channels = channels_;
    out->frames = frames_;
    out->sampleRate = sampleRate_;
    out->levels.push_back(base_);
    if (inOpen_ > 0)
        for (std::size_t c = 0; c < lanes; ++c) out->levels[0].push_back(peak(open_[c]));
    while (out->levels.back().size() > 2 * lanes) {
        const auto& fine = out->levels.back();
        const std::size_t count = fine.size() / lanes;
        std::vector<WaveformPeaks::Peak> coarse((count + 1) / 2 * lanes);
        for (std::size_t i = 0; i < count; ++i)
            for (std::size_t c = 0; c < lanes; ++c) {
                auto& to = coarse[i / 2 * lanes + c];
                const auto& from = fine[i * lanes + c];
                to = i % 2 == 0 ? from : WaveformPeaks::Peak{std::min(to.low, from.low), std::max(to.high, from.high)};
            }
        out->levels.push_back(std::move(coarse));
    }
    return out;
}

WaveformPeaksPtr peaksOf(const AudioData& audio) {
    PeakBuilder builder(audio.numChannels(), audio.sampleRate);
    if (audio.numChannels() > 0) {
        constexpr std::int64_t kPiece = 1 << 20;
        for (std::int64_t at = 0; at < audio.frames(); at += kPiece) builder.add(audio.channel(0) + at, audio.channel(1) + at, static_cast<int>(std::min(kPiece, audio.frames() - at)));
    }
    return builder.finish();
}

}  // namespace bitlody::engine
