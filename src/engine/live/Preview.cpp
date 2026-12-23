#include "engine/live/Preview.h"

#include "engine/media/AudioFiles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>
#include <utility>

namespace bitlody::engine {

namespace {

constexpr double kLongest = 600.0;          // seconds
constexpr double kHeadStart = 0.1;          // seconds that are decoded before a file starts
constexpr int kFade = 240;                  // frames, when one file replaces another

}  // namespace

Preview::~Preview() {
    for (auto& c : clips_) c->cancelled = true;
}

void Preview::play(const juce::File& file, float gain, double sampleRate) {
    auto clip = std::make_shared<Clip>();
    clip->gain = gain;
    send(clip);
    background_.add([file, sampleRate, clip = std::move(clip)] {
        try {
            decode(file, sampleRate, *clip);
        } catch (const std::bad_alloc&) {}      // what is there is played
        clip->complete.store(true, std::memory_order_release);
    }, true);
}

void Preview::stop() {
    if (!playing()) return;
    auto nothing = std::make_shared<Clip>();
    nothing->complete = nothing->finished = true;
    send(std::move(nothing));
}

void Preview::send(std::shared_ptr<Clip> clip) {
    if (newest_) newest_->cancelled = true;
    newest_ = clip;
    clips_.push_back(std::move(clip));
    if (Clip* missed = incoming_.exchange(newest_.get(), std::memory_order_acq_rel)) missed->released = true;
    collect();
}

void Preview::collect() {
    if (newest_ && newest_->released.load(std::memory_order_acquire)) newest_.reset();
    std::erase_if(clips_, [](const auto& c) { return c->released.load(std::memory_order_acquire); });
}

void Preview::decode(const juce::File& file, double sampleRate, Clip& clip) {
    const auto reader = openAudioFile(file);
    if (!reader || reader->sampleRate <= 0.0 || clip.cancelled) return;
    const auto size = std::min<std::int64_t>(reader->lengthInSamples, static_cast<std::int64_t>(kLongest * reader->sampleRate));
    if (size <= 0) return;
    clip.sampleRate = reader->sampleRate;
    clip.kernel = &SincKernel::forSpeed(clip.sampleRate / sampleRate);
    clip.l.reset(new float[static_cast<std::size_t>(size)]);
    if (reader->numChannels > 1) clip.r.reset(new float[static_cast<std::size_t>(size)]);
    std::int64_t filled = 0;
    readAudio(*reader, [&](const float* l, const float* r, int frames) {
        const int n = static_cast<int>(std::min<std::int64_t>(frames, size - filled));
        std::copy_n(l, n, clip.l.get() + filled);
        if (clip.r) std::copy_n(r, n, clip.r.get() + filled);
        filled += n;
        clip.ready.store(filled, std::memory_order_release);
        return filled < size && !clip.cancelled;
    });
}

void Preview::release(Voice& voice) noexcept {
    if (voice.clip != nullptr) voice.clip->released.store(true, std::memory_order_release);
    voice = {};
}

void Preview::process(double sampleRate, float* l, float* r, int frames) noexcept {
    if (Clip* next = incoming_.exchange(nullptr, std::memory_order_acq_rel)) {
        release(leaving_);
        if (voice_.position > 0.0) {
            leaving_ = std::exchange(voice_, {});
            leaving_.fade.glide(0.0f, kFade);
        }
        release(voice_);
        voice_.clip = next;
        voice_.fade.snap(1.0f);
    }
    for (Voice* v : {&voice_, &leaving_}) {
        if (v->clip == nullptr) continue;
        render(*v, sampleRate, l, r, frames);
        if (v->clip->finished.load(std::memory_order_relaxed) || (v == &leaving_ && !v->fade.moving())) release(*v);
    }
}

void Preview::render(Voice& v, double sampleRate, float* l, float* r, int frames) noexcept {
    Clip& c = *v.clip;
    const bool complete = c.complete.load(std::memory_order_acquire);       // before `ready`, which is final then
    const std::int64_t ready = c.ready.load(std::memory_order_acquire);
    if (ready == 0) {
        if (complete) c.finished.store(true, std::memory_order_release);
        return;
    }
    if (!complete && v.position == 0.0 && static_cast<double>(ready) < kHeadStart * c.sampleRate) return;
    const float* left = c.l.get();
    const float* right = c.r ? c.r.get() : left;
    const double step = c.sampleRate / sampleRate;
    std::array<float, SincKernel::kMaxTaps> weights;
    for (int i = 0; i < frames; ++i) {
        const double whole = std::floor(v.position);
        const auto index = static_cast<std::int64_t>(whole);
        if (index >= ready || (!complete && index + c.kernel->taps() >= ready)) {
            if (complete) c.finished.store(true, std::memory_order_release);
            return;     // otherwise the decoder is late and playback waits for it
        }
        const float g = c.gain * v.fade.next();
        if (step == 1.0) {
            l[i] += left[index] * g;
            r[i] += right[index] * g;
        } else {
            c.kernel->weights(v.position - whole, weights.data());
            const float x = c.kernel->apply(weights.data(), left, ready, index);
            l[i] += x * g;
            r[i] += (right == left ? x : c.kernel->apply(weights.data(), right, ready, index)) * g;
        }
        v.position += step;
    }
}

}  // namespace bitlody::engine
