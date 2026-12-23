#pragma once
// Plays the notes of a note effect and guarantees that every note that starts also ends, exactly once.
//
// Notes are added with their start and end, or with an open end that release() sets later. A pitch sounds
// only once per channel: when it starts again, the older note ends first. So note-offs are never ambiguous,
// not even for plug-ins that know nothing but pitches.
//
// All times are frames since the last reset of the device.
#include "devices/Device.h"

#include <array>
#include <cstdint>

namespace bitlody::fx {

class NotePlayer {
public:
    static constexpr std::int64_t kOpen = INT64_MAX;
    static constexpr int kMaxWaiting = 512, kMaxSounding = 256;

    struct Note {
        std::int64_t start = 0;
        std::int64_t end = kOpen;               // kOpen: until release()
        std::uint32_t press = 0;                // the key press that caused it, see NoteEffect::Key
        std::uint32_t noteId = 0;               // of the note in the song, 0 = played live
        float velocity = 1.0f;
        int offset = 0;                         // release() is delayed by this, like the start was
        std::uint8_t pitch = 60, channel = 0;
        bool yields = false;                    // left out when a key holds the same pitch at that moment
        bool held = false;                      // set by add(): sounds as long as its key is down
    };

    void clear() noexcept { waitingCount_ = soundingCount_ = 0; }

    bool add(const Note& note) noexcept;        // false when there is no room left
    // The key was lifted: its open notes end.
    void release(std::uint32_t press, std::int64_t time) noexcept;
    // Notes of a key that have not started yet become at most this long.
    void shorten(std::uint32_t press, std::int64_t length) noexcept;
    // Ends what sounds and forgets what would follow. songOnly spares what is played live.
    void cut(std::int64_t time, bool songOnly) noexcept;

    // Writes the events of a block. Once per block, after everything else.
    void play(EventBuffer& out, std::int64_t from, int frames) noexcept;

    int sounding() const noexcept { return soundingCount_; }

private:
    void start(const Note& note, EventBuffer& out, std::int64_t from) noexcept;
    void finish(int index, std::int64_t time, EventBuffer& out, std::int64_t from) noexcept;

    std::array<Note, kMaxWaiting> waiting_;     // sorted by start
    std::array<Note, kMaxSounding> sounding_;
    int waitingCount_ = 0, soundingCount_ = 0;
};

}  // namespace bitlody::fx
