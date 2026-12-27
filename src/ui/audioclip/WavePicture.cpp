#include "ui/audioclip/WavePicture.h"

#include "ui/audioclip/ClipTime.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::audioclip {

namespace {

constexpr float kThinnest = 0.6f;               // half the height of silence, so that the line never breaks

// Louder and softer than drawn: how much of a column is left after gain and fades.
float gainAt(const WaveLook& look, double place) noexcept {
    float g = look.gain;
    if (place < look.begin || place >= look.end) return g;
    if (place - look.begin < look.fadeIn) g *= fadeGain((place - look.begin) / look.fadeIn);
    if (look.end - place < look.fadeOut) g *= fadeGain((look.end - place) / look.fadeOut);
    return g;
}

}  // namespace

void WavePicture::setSource(WaveformPeaksPtr peaks, AudioDataPtr audio, bool reversed) {
    if (peaks == peaks_ && audio == audio_ && reversed == reversed_) return;
    peaks_ = std::move(peaks);
    audio_ = std::move(audio);
    reversed_ = reversed;
    ++source_;
}

void WavePicture::setLoop(double origin, double period, double end) {
    if (period == period_ && (period <= 0 || (origin == origin_ && end == end_))) return;
    origin_ = origin;
    period_ = period;
    end_ = end;
    ++source_;
}

float WavePicture::loudest() const noexcept {
    if (!peaks_ || peaks_->levels.empty()) return 0.0f;
    int most = 0;                               // the coarsest level has only a few entries
    for (const auto& p : peaks_->levels.back()) most = std::max({most, static_cast<int>(p.high), -static_cast<int>(p.low)});
    return static_cast<float>(most) / 127.0f;
}

void WavePicture::draw(Canvas& c, const WaveAxis& axis, RectF area, int channel, const WaveLook& look) {
    if (isEmpty() || area.h < 2.0f || area.w < 1.0f) return;
    const int lane = channel < 0 ? 2 : channel;
    // From two units per sample on single samples can be told apart: then they are joined by a line.
    if (audio_ && period_ <= 0 && axis.perUnit() * audio_->sampleRate < 0.5) drawSamples(c, axis, area, std::max(0, channel), look);
    else drawColumns(c, axis, area, lane, channel, look);
}

// ------------------------------------------------------------------------------------------- columns
WavePicture::Column WavePicture::fromSamples(int channel, double from, double to) const noexcept {
    const auto size = static_cast<double>(audio_->frames());
    if (reversed_) std::tie(from, to) = std::pair{size - to, size - from};
    // One more than fits, so that a column reaches to where the next one begins.
    const auto first = static_cast<std::int64_t>(std::floor(std::max(0.0, from))), last = static_cast<std::int64_t>(std::min(size - 1.0, std::floor(to)));
    if (last < first || to <= 0.0) return {};
    Column out{1.0e9f, -1.0e9f, 0.0f};
    const int all = std::min(2, audio_->numChannels());
    for (int ch = std::max(0, channel); ch < (channel < 0 ? all : channel + 1); ++ch) {
        const float* x = audio_->channel(ch);
        for (std::int64_t i = first; i <= last; ++i) {
            out.low = std::min(out.low, x[i]);
            out.high = std::max(out.high, x[i]);
        }
    }
    out.body = std::max(out.high, -out.low);
    return out;
}

WavePicture::Column WavePicture::fromPeaks(int channel, double from, double to) const noexcept {
    const auto size = static_cast<double>(peaks_->frames);
    if (reversed_) std::tie(from, to) = std::pair{size - to, size - from};
    if (to <= 0.0 || from >= size || peaks_->levels.empty() || peaks_->levels[0].empty()) return {};
    from = std::max(0.0, from);
    to = std::min(size, to);
    // So coarse that a column consists of 8 to 16 parts: enough to tell how loud it is on average.
    std::size_t level = 0;
    double step = WaveformPeaks::kBaseFrames;
    while (level + 1 < peaks_->levels.size() && step * 16.0 <= to - from) {
        ++level;
        step *= 2.0;
    }
    const auto& entries = peaks_->levels[level];
    const std::int64_t lanes = std::max(1, peaks_->channels), count = static_cast<std::int64_t>(entries.size()) / lanes;
    const std::int64_t first = std::clamp<std::int64_t>(static_cast<std::int64_t>(from / step), 0, count - 1);
    const std::int64_t last = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::ceil(to / step)) - 1, first, count - 1);
    int low = 127, high = -127, sum = 0;
    for (std::int64_t i = first; i <= last; ++i) {
        int loudest = 0;
        for (std::int64_t lane = channel < 0 ? 0 : std::min<std::int64_t>(channel, lanes - 1), end = channel < 0 ? lanes : lane + 1; lane < end; ++lane) {
            const auto& p = entries[static_cast<std::size_t>(i * lanes + lane)];
            low = std::min<int>(low, p.low);
            high = std::max<int>(high, p.high);
            loudest = std::max({loudest, static_cast<int>(p.high), -static_cast<int>(p.low)});
        }
        sum += loudest;
    }
    return {static_cast<float>(low) / 127.0f, static_cast<float>(high) / 127.0f, static_cast<float>(sum) / (127.0f * static_cast<float>(last - first + 1))};
}

void WavePicture::measure(Lane& lane, int channel, std::int64_t first, int count, double scale) const {
    const double perColumn = scale * kStep * sampleRate();
    lane.columns.resize(static_cast<std::size_t>(count));
    lane.first = first;
    lane.scale = scale;
    lane.source = source_;
    const bool close = isClose(perColumn) || !peaks_;
    for (int i = 0; i < count; ++i) {
        double from = static_cast<double>(first + i) * perColumn, to = from + perColumn;
        if (period_ > 0 && from >= origin_ * sampleRate() && from < end_ * sampleRate()) {
            const double length = period_ * sampleRate(), zero = origin_ * sampleRate();
            from = zero + std::fmod(from - zero, length);
            to = std::min(zero + length, from + perColumn);
        }
        lane.columns[static_cast<std::size_t>(i)] = close ? fromSamples(channel, from, to) : fromPeaks(channel, from, to);
    }
}

void WavePicture::drawColumns(Canvas& c, const WaveAxis& axis, RectF area, int laneIndex, int channel, const WaveLook& look) {
    // Columns belong to places and not to pixels, so that the picture does not flicker while it moves.
    const double scale = axis.perUnit(), width = scale * kStep;
    const RectF seen = c.clip();
    const float left = std::max(area.x, seen.x), right = std::min(area.right(), seen.right());
    if (right <= left) return;
    const auto first = static_cast<std::int64_t>(std::floor(axis.placeAt(left - area.x) / width)) - 1;
    const auto last = static_cast<std::int64_t>(std::floor(axis.placeAt(right - area.x) / width)) + 1;
    const int count = static_cast<int>(last - first + 1);
    Lane& lane = lanes_[static_cast<std::size_t>(laneIndex)];
    if (lane.source != source_ || lane.scale != scale || lane.first > first || lane.first + static_cast<std::int64_t>(lane.columns.size()) <= last) measure(lane, channel, first, count, scale);

    const float middle = area.cy(), half = area.h * 0.5f, limit = half;
    const Color soft = look.inside.withAlpha(0.5f), body = look.inside, dimSoft = look.outside.withAlpha(0.45f), dimBody = look.outside;
    float x = area.x + axis.xOf(static_cast<double>(first) * width);
    const Column* column = &lane.columns[static_cast<std::size_t>(first - lane.first)];
    const auto heights = [&](const Column& v, double place) {
        const float g = gainAt(look, place) * look.zoom * half;
        return Column{std::min(limit, std::max(kThinnest, -v.low * g)), std::min(limit, std::max(kThinnest, v.high * g)), std::max(kThinnest, v.body * g * 0.82f)};
    };
    Column before = heights(*column, (static_cast<double>(first) + 0.5) * width);
    for (int i = 1; i < count; ++i) {
        ++column;
        x += kStep;
        const double place = (static_cast<double>(first + i) + 0.5) * width;
        const Column now = heights(*column, place);
        const bool inside = place >= look.begin && place < look.end;
        const float at = x - 0.5f * kStep;
        c.trapezoid(at, kStep, middle - before.high, middle - now.high, middle + before.low, middle + now.low, inside ? soft : dimSoft);
        const auto inner = [&](float edge, float b) { return std::min(edge, b); };
        c.trapezoid(at, kStep, middle - inner(before.high, before.body), middle - inner(now.high, now.body), middle + inner(before.low, before.body), middle + inner(now.low, now.body), inside ? body : dimBody);
        if (inside) {
            const float g = gainAt(look, place);
            if (column->high * g > 1.0005f) c.rect({at, area.y, kStep, 2.0f}, look.over);
            if (column->low * g < -1.0005f) c.rect({at, area.bottom() - 2.0f, kStep, 2.0f}, look.over);
        }
        before = now;
    }
}

// ------------------------------------------------------------------------------------------- samples
void WavePicture::drawSamples(Canvas& c, const WaveAxis& axis, RectF area, int channel, const WaveLook& look) {
    const double rate = audio_->sampleRate, size = static_cast<double>(audio_->frames());
    const double unitsPerSample = 1.0 / (axis.perUnit() * rate);
    const float* x = audio_->channel(channel);
    const auto first = static_cast<std::int64_t>(std::max(0.0, std::floor(axis.start() * rate) - 1.0)), last = static_cast<std::int64_t>(std::min(size - 1.0, std::ceil(axis.end() * rate) + 1.0));
    if (last <= first) return;
    const float middle = area.cy(), half = area.h * 0.5f - 1.0f;
    const bool dots = unitsPerSample >= 6.0;

    // One line for each stretch of the same colour. A sample is held for a moment of its own: in the middle of it.
    const auto place = [&](std::int64_t i) { return (static_cast<double>(i) + 0.5) / rate; };
    const auto value = [&](std::int64_t i) { return x[reversed_ ? static_cast<std::int64_t>(size) - 1 - i : i]; };
    std::int64_t from = first;
    while (from < last) {
        const bool inside = place(from) >= look.begin && place(from) < look.end;
        const Color ink = inside ? look.inside : look.outside;
        line_.clear();
        std::int64_t i = from;
        for (; i <= last; ++i) {
            const double at = place(i);
            const float y = value(i) * gainAt(look, at) * look.zoom;
            line_.push_back({area.x + axis.xOf(at), middle - std::clamp(y, -1.0f, 1.0f) * half});
            if ((at >= look.begin && at < look.end) != inside) break;       // the point where the colour changes belongs to both
        }
        c.polyline(line_, ink, 1.6f);
        if (dots)
            for (const auto& p : line_) {
                c.rect({p.x - 0.5f, std::min(p.y, middle), 1.0f, std::abs(p.y - middle)}, ink.withAlpha(0.35f));
                c.circle(p.x, p.y, 2.4f, ink);
            }
        from = std::max(i, from + 1);
    }
}

}  // namespace bitlody::ui::audioclip
