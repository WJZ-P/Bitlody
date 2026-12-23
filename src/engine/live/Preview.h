#pragma once
// Plays files from the browser, outside the song and behind the master. A file starts as soon as its
// first moments are decoded, however long it is.
#include "engine/Background.h"
#include "engine/graph/Lockfree.h"
#include "engine/graph/Mixing.h"
#include "engine/graph/Sinc.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::engine {

class Preview {
public:
    Preview() : background_("Bitlody preview", 1, juce::Thread::Priority::normal) {}
    ~Preview();

    // ---- Message thread
    void play(const juce::File& file, float gain, double sampleRate);   // replaces what is playing; the rate is that of the output
    void stop();
    bool playing() const noexcept { return newest_ && !newest_->finished.load(std::memory_order_acquire); }
    void collect();                                     // frees what has been played
    void wait() { background_.wait(); }                 // until everything is decoded

    // ---- Audio thread. Adds to l/r.
    void process(double sampleRate, float* l, float* r, int frames) noexcept;

private:
    struct Clip {
        float gain = 1.0f;
        // Written by the decoder before `ready` moves on from 0.
        double sampleRate = 48000.0;
        const SincKernel* kernel = nullptr;
        std::unique_ptr<float[]> l, r;                  // r is null for mono files
        std::atomic<std::int64_t> ready{0};             // frames that can be played
        std::atomic<bool> complete{false};              // nothing will be added
        std::atomic<bool> cancelled{false};             // the decoder can stop
        std::atomic<bool> finished{false};              // played to the end
        std::atomic<bool> released{false};              // the audio thread does not use it any more
    };
    struct Voice {                                      // what the audio thread is playing
        Clip* clip = nullptr;
        double position = 0.0;
        GainRamp fade;
    };
    static void decode(const juce::File& file, double sampleRate, Clip& clip);
    static void render(Voice& voice, double sampleRate, float* l, float* r, int frames) noexcept;
    static void release(Voice& voice) noexcept;
    void send(std::shared_ptr<Clip> clip);

    std::vector<std::shared_ptr<Clip>> clips_;          // everything the audio thread may still use
    std::shared_ptr<Clip> newest_;
    std::atomic<Clip*> incoming_{nullptr};
    Voice voice_, leaving_;                             // audio thread
    Background background_;                             // the last member: its thread uses the others
};

}  // namespace bitlody::engine
