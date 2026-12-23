#pragma once
// Base class of the effects that rewrite notes.
//
// It keeps account of the keys that are down and gives each press a number. An effect decides in press()
// what to play and adds notes with that number to `notes`; they end when the key is lifted, unless they
// have an end of their own. Everything that is not a note passes through unchanged.
//
// What stops notes: lifting the key, "all notes off", and the stop button for everything that comes from
// the song, including what would still follow. After a jump or a loop, notes that are on their way ring
// out like the echoes of an audio delay. When the effect is switched off, the engine calls reset() and
// tells the instrument to release its notes.
#include "devices/effects/Effect.h"
#include "devices/effects/NotePlayer.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace bitlody::fx {

class NoteEffect : public ParamDevice {
public:
    void prepare(double sampleRate, int maxFrames) final;
    void reset() noexcept final;
    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept final;
    double tailSeconds() const noexcept final { return tail_.load(std::memory_order_relaxed); }

protected:
    struct Key {
        std::uint8_t pitch = 60, channel = 0;
        float velocity = 1.0f;
        std::uint32_t noteId = 0;       // of the note in the song, 0 = played live
        std::uint32_t press = 0;        // counts presses
        std::int64_t time = 0;          // frame in which it went down
    };

    virtual void clear() noexcept {}
    virtual void update() noexcept {}                       // parameters changed
    virtual void begin() noexcept {}                        // a block starts; info() is known
    virtual void until(int /*frame*/) noexcept {}           // the events before this frame of the block have been delivered
    virtual void press(const Key& key) noexcept = 0;
    virtual void release(const Key& key, std::int64_t time) noexcept { notes.release(key.press, time); }
    virtual void silence(bool /*songOnly*/) noexcept {}     // all notes off, or the song was stopped (songOnly)

    // A note like the key, starting `offset` frames after it and ending as much after it is lifted.
    static NotePlayer::Note noteOf(const Key& key, int offset = 0) noexcept;

    const ProcessInfo& info() const noexcept { return info_; }
    double beatsPerFrame() const noexcept { return info_.bpm / (60.0 * info_.sampleRate); }
    int framesFor(double milliseconds) const noexcept { return static_cast<int>(milliseconds * 0.001 * info_.sampleRate + 0.5); }
    std::int64_t now() const noexcept { return now_; }      // first frame of the block, counted from the last reset
    // Position in the song of a moment in this block, in quarter notes.
    double beatAt(std::int64_t time) const noexcept { return info_.beat + static_cast<double>(time - now_) * beatsPerFrame(); }
    void setTail(double seconds) noexcept { tail_.store(seconds, std::memory_order_relaxed); }

    NotePlayer notes;

private:
    static constexpr int kMaxKeys = 256;

    void deliver(const Event& e, EventBuffer& out) noexcept;

    ProcessInfo info_;
    std::array<Event, EventBuffer::kCapacity> input_;
    std::array<Key, kMaxKeys> keys_;
    int keyCount_ = 0;
    std::uint32_t presses_ = 0;
    std::int64_t now_ = 0;
    bool wasPlaying_ = false;
    std::atomic<double> tail_{0.0};
};

}  // namespace bitlody::fx
