#include "host/MidiEvents.h"

#include <algorithm>
#include <cmath>

namespace bitlody::host {

namespace {

constexpr int kSustain = 64, kAllSoundOff = 120, kResetControllers = 121, kAllNotesOff = 123;

int toSevenBits(float value) noexcept {
    return std::isfinite(value) ? std::clamp(static_cast<int>(std::lround(value * 127.0f)), 0, 127) : 0;
}

}  // namespace

DecodedMidi decodeMidi(const std::uint8_t* bytes, int size) noexcept {
    DecodedMidi out;
    if (size < 2 || bytes[0] < 0x80 || bytes[0] >= 0xf0) return out;
    const int kind = bytes[0] & 0xf0;
    const bool twoBytes = kind == 0xc0 || kind == 0xd0;
    if (!twoBytes && size < 3) return out;
    const auto channel = static_cast<std::uint8_t>(bytes[0] & 0x0f);
    const auto a = static_cast<std::uint8_t>(bytes[1] & 0x7f), b = static_cast<std::uint8_t>(twoBytes ? 0 : bytes[2] & 0x7f);
    const auto add = [&](Event::Type type, int pitch, float value) {
        Event e;
        e.type = type;
        e.channel = channel;
        e.pitch = static_cast<std::uint8_t>(pitch);
        e.value = value;
        out.events[static_cast<std::size_t>(out.count++)] = e;
    };
    switch (kind) {
        case 0x80: add(Event::Type::noteOff, a, 0.0f); break;
        case 0x90:
            if (b == 0) add(Event::Type::noteOff, a, 0.0f);     // the usual way to say it, saves a byte on the wire
            else add(Event::Type::noteOn, a, static_cast<float>(b) / 127.0f);
            break;
        case 0xb0:
            if (a < kAllSoundOff) add(Event::Type::control, a, static_cast<float>(b) / 127.0f);
            else if (a == kAllSoundOff) add(Event::Type::allSoundOff, 0, 0.0f);
            else if (a >= kAllNotesOff) add(Event::Type::allNotesOff, 0, 0.0f);     // 124..127 change the mode, which includes it
            else if (a == kResetControllers) {
                add(Event::Type::control, 1, 0.0f);         // modulation
                add(Event::Type::control, 11, 1.0f);        // expression
                add(Event::Type::control, kSustain, 0.0f);
                add(Event::Type::pressure, 0, 0.0f);
                add(Event::Type::pitchBend, 0, 0.0f);
            }
            break;
        case 0xd0: add(Event::Type::pressure, 0, static_cast<float>(a) / 127.0f); break;
        case 0xe0: {
            const int bend = (a | (b << 7)) - 8192;
            add(Event::Type::pitchBend, 0, static_cast<float>(bend) / (bend < 0 ? 8192.0f : 8191.0f));
            break;
        }
        default: break;     // key pressure and program change have no counterpart
    }
    return out;
}

void MidiWriter::put(int status, int channel, int data1, int data2, int frame) noexcept {
    if (count_ == kMessages) return;
    const std::uint8_t bytes[] = {static_cast<std::uint8_t>(status | channel), static_cast<std::uint8_t>(data1), static_cast<std::uint8_t>(data2)};
    buffer_.addEvent(bytes, status == 0xd0 ? 2 : 3, frame);
    ++count_;
}

void MidiWriter::noteOff(int channel, int pitch, int frame) noexcept {
    keys_[static_cast<std::size_t>(channel)][static_cast<std::size_t>(pitch)].down = false;
    put(0x80, channel, pitch, 64, frame);
}

void MidiWriter::add(const Event& e, int frame) noexcept {
    const int channel = e.channel & 0x0f, pitch = e.pitch & 0x7f;
    Key& key = keys_[static_cast<std::size_t>(channel)][static_cast<std::size_t>(pitch)];
    switch (e.type) {
        case Event::Type::noteOn:
            if (key.down) noteOff(channel, pitch, frame);
            key = {e.noteId, true};
            put(0x90, channel, pitch, std::max(1, toSevenBits(e.value)), frame);
            break;
        case Event::Type::noteOff:
            // Id 0 is live input and fits every note, as in dsp::VoicePool.
            if (key.down && (e.noteId == 0 || key.noteId == 0 || e.noteId == key.noteId)) noteOff(channel, pitch, frame);
            break;
        case Event::Type::control: put(0xb0, channel, pitch, toSevenBits(e.value), frame); break;
        case Event::Type::pressure: put(0xd0, channel, toSevenBits(e.value), 0, frame); break;
        case Event::Type::pitchBend: {
            const float v = std::isfinite(e.value) ? std::clamp(e.value, -1.0f, 1.0f) : 0.0f;
            const int bend = 8192 + static_cast<int>(std::lround(v * (v < 0.0f ? 8192.0f : 8191.0f)));
            put(0xe0, channel, bend & 0x7f, bend >> 7, frame);
            break;
        }
        case Event::Type::allNotesOff: endNotes(frame, false); return;
        case Event::Type::allSoundOff: endNotes(frame, true); return;
    }
    active_ |= 1u << channel;
    touched_ |= 1u << channel;
}

void MidiWriter::endNotes(int frame, bool atOnce) noexcept {
    const std::uint32_t channels = atOnce ? touched_ : active_;
    active_ &= ~channels;
    if (atOnce) touched_ = 0;
    for (int channel = 0; channel < 16; ++channel) {
        if ((channels & (1u << channel)) == 0) continue;
        for (int pitch = 0; pitch < 128; ++pitch)
            if (keys_[static_cast<std::size_t>(channel)][static_cast<std::size_t>(pitch)].down) noteOff(channel, pitch, frame);
        put(0xb0, channel, kSustain, 0, frame);
        put(0xb0, channel, kAllNotesOff, 0, frame);
        if (!atOnce) continue;
        put(0xb0, channel, kAllSoundOff, 0, frame);
        put(0xb0, channel, kResetControllers, 0, frame);
        put(0xe0, channel, 0, 64, frame);       // many plug-ins leave the pitch wheel out of the reset
    }
}

}  // namespace bitlody::host
