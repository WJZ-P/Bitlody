#include "devices/effects/Effect.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>

namespace bitlody::fx {

void ParamDevice::bind(std::shared_ptr<const ParamRanges> ranges) {
    ranges_ = std::move(ranges);
    values_.clear();
    for (const auto& r : *ranges_) values_.push_back(r.def);
}

void ParamDevice::setParam(int index, float value) {
    if (index < 0 || index >= static_cast<int>(values_.size()) || !std::isfinite(value)) return;
    const ParamRange& r = (*ranges_)[static_cast<std::size_t>(index)];
    value = std::clamp(value, r.min, r.max);
    if (r.whole) value = std::round(value);
    float& current = values_[static_cast<std::size_t>(index)];
    changed_ = changed_ || current != value;
    current = value;
}

namespace {

// A plug-in earlier in the chain may produce NaN or absurd levels. One such sample would stay in
// every feedback path for ever, or take many seconds to fade.
constexpr float kSaneLevel = 100.0f;       // +40 dBFS

void cleanInput(float* x, int frames) noexcept {
    for (int i = 0; i < frames; ++i) {
        const float v = x[i];
        x[i] = v == v ? std::clamp(v, -kSaneLevel, kSaneLevel) : 0.0f;
    }
}

// Returns the peak, or a negative number when the signal contains NaN or infinity.
float peakOf(const float* x, int frames) noexcept {
    float peak = 0.0f;
    bool sane = true;
    for (int i = 0; i < frames; ++i) {
        const float v = std::abs(x[i]);
        sane = sane && v < 1.0e8f;
        peak = std::max(peak, v);
    }
    return sane ? peak : -1.0f;
}

}  // namespace

void AudioEffect::prepare(double sampleRate, int) {
    rate_ = sampleRate;
    start();
    reset();
}

void AudioEffect::reset() noexcept {
    chunkPos_ = 0;
    fresh_ = true;
    // It may be a long time until the next block, for example when the effect is switched off.
    for (auto* level : {&visuals.peakL, &visuals.peakR, &visuals.reductionDb}) level->store(0.0f, std::memory_order_relaxed);
    for (auto& value : visuals.values) value.store(0.0f, std::memory_order_relaxed);
    clear();
}

void AudioEffect::process(const ProcessInfo& info, EventBuffer&, float* left, float* right) noexcept {
    const juce::ScopedNoDenormals noDenormals;
    if (info.frames <= 0) return;
    cleanInput(left, info.frames);
    cleanInput(right, info.frames);
    if (takeChanges() || fresh_) update(fresh_);
    fresh_ = false;
    render(info, left, right);

    float peakL = peakOf(left, info.frames), peakR = peakOf(right, info.frames);
    if (peakL < 0.0f || peakR < 0.0f) {   // never poison the mix
        reset();
        std::fill(left, left + info.frames, 0.0f);
        std::fill(right, right + info.frames, 0.0f);
        peakL = peakR = 0.0f;
    }
    visuals.peakL.store(peakL, std::memory_order_relaxed);
    visuals.peakR.store(peakR, std::memory_order_relaxed);
    visuals.output.writeMono(left, right, info.frames);
}

}  // namespace bitlody::fx
