#include "devices/effects/NoteEffect.h"

#include <algorithm>

namespace bitlody::fx {

NotePlayer::Note NoteEffect::noteOf(const Key& key, int offset) noexcept {
    NotePlayer::Note n;
    n.start = key.time + offset;
    n.press = key.press;
    n.noteId = key.noteId;
    n.velocity = key.velocity;
    n.offset = offset;
    n.pitch = key.pitch;
    n.channel = key.channel;
    return n;
}

void NoteEffect::prepare(double sampleRate, int) {
    info_.sampleRate = sampleRate;
    reset();
}

void NoteEffect::reset() noexcept {
    notes.clear();
    keyCount_ = 0;
    presses_ = 0;
    now_ = 0;
    wasPlaying_ = false;
    visuals.voices.store(0, std::memory_order_relaxed);
    clear();
}

void NoteEffect::process(const ProcessInfo& info, EventBuffer& events, float*, float*) noexcept {
    if (info.frames <= 0) return;
    info_ = info;
    const int count = events.size();
    std::copy(events.begin(), events.end(), input_.begin());
    events.clear();
    if (takeChanges()) update();

    if (wasPlaying_ && !info.playing) {
        silence(true);
        notes.cut(now_, true);
    }
    wasPlaying_ = info.playing;

    begin();
    for (int i = 0; i < count; ++i) {
        Event& e = input_[static_cast<std::size_t>(i)];
        e.frame = std::clamp(e.frame, 0, info.frames - 1);
        until(e.frame);
        deliver(e, events);
    }
    until(info.frames);
    notes.play(events, now_, info.frames);
    now_ += info.frames;
    visuals.voices.store(notes.sounding(), std::memory_order_relaxed);
}

void NoteEffect::deliver(const Event& e, EventBuffer& out) noexcept {
    const std::int64_t time = now_ + e.frame;
    switch (e.type) {
        case Event::Type::noteOn: {
            if (keyCount_ == kMaxKeys) return;      // a note that could not be tracked must not start
            Key& key = keys_[static_cast<std::size_t>(keyCount_++)];
            key = {e.pitch, e.channel, e.value, e.noteId, ++presses_, time};
            press(key);
            return;
        }
        case Event::Type::noteOff:
            // The same key may be down twice: the older press ends. The channel does not count, because the
            // engine leaves it out when it releases keys on its own.
            for (int i = 0; i < keyCount_; ++i) {
                const Key key = keys_[static_cast<std::size_t>(i)];
                if (key.pitch != e.pitch || key.noteId != e.noteId) continue;
                std::move(keys_.begin() + i + 1, keys_.begin() + keyCount_, keys_.begin() + i);
                --keyCount_;
                release(key, time);
                return;
            }
            out.add(e);                             // it started before this effect was there
            return;
        case Event::Type::allNotesOff:
        case Event::Type::allSoundOff:
            keyCount_ = 0;
            silence(false);
            notes.cut(time, false);
            out.add(e);
            return;
        case Event::Type::control:
        case Event::Type::pitchBend:
        case Event::Type::pressure:
            out.add(e);
            return;
    }
}

}  // namespace bitlody::fx
