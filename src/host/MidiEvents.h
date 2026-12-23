#pragma once
// Translation between MIDI bytes and the engine's Event, in both directions. No allocation, no locks.
#include "devices/Device.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cstdint>

namespace bitlody::host {

// One MIDI message as events. Usually one, none for what the engine has no use for (clock, active
// sensing, sysex, program changes), several for "reset all controllers".
struct DecodedMidi {
    std::array<Event, 6> events{};
    int count = 0;
    const Event* begin() const noexcept { return events.data(); }
    const Event* end() const noexcept { return events.data() + count; }
};
DecodedMidi decodeMidi(const std::uint8_t* bytes, int size) noexcept;

// Writes the events of a block as MIDI for a plug-in. MIDI has no note ids, so this keeps track of the
// keys that are down: a note that starts while its key is still held is preceded by a note-off, and the
// late note-off of the earlier note is dropped. It also knows how to end everything that sounds, which
// plug-ins do not all do by themselves when they are asked to.
class MidiWriter {
public:
    MidiWriter() { buffer_.ensureSize(kBytes); }

    // Starts a new block. (Some Audio Units hand back another buffer than they got, hence the check of the size.)
    void clear() noexcept { buffer_.clear(); buffer_.ensureSize(kBytes); count_ = 0; }
    void add(const Event& event, int frame) noexcept;
    // Note-offs for all held keys and pedals up; with `atOnce` also "all sound off" and controllers back to normal.
    void endNotes(int frame, bool atOnce) noexcept;
    juce::MidiBuffer& buffer() noexcept { return buffer_; }

private:
    struct Key { std::uint32_t noteId = 0; bool down = false; };
    void put(int status, int channel, int data1, int data2, int frame) noexcept;
    void noteOff(int channel, int pitch, int frame) noexcept;

    // The buffer never grows. This is enough for the worst EventBuffer: all 2048 keys held before the block,
    // then notes alternating with "all sound off", which writes at most 5 messages per note since the last one.
    static constexpr int kMessages = 6400;
    static constexpr int kBytes = kMessages * (3 + static_cast<int>(sizeof(std::int32_t) + sizeof(std::uint16_t)));

    juce::MidiBuffer buffer_;
    std::array<std::array<Key, 128>, 16> keys_{};
    std::uint32_t active_ = 0, touched_ = 0;    // channels (bits) with messages since the last end of notes / of all sound
    int count_ = 0;
};

}  // namespace bitlody::host
