#pragma once
// Voice management shared by the polyphonic instruments: allocation with stealing, note matching,
// sustain pedal, mono/legato with last-note priority.
//
// Voice must provide:
//   void start(int pitch, float velocity, bool legato);   // legato: glide on without restarting envelopes
//   void release();                                       // key up
//   void kill() noexcept;                                 // silence now (a few ms fade is up to the voice)
//   bool active() const noexcept;                         // still sounding
//   float loudness() const noexcept;                      // for choosing which voice to steal
#include "devices/Device.h"

#include <array>

namespace bitlody::dsp {

template <class Voice, int MaxVoices>
class VoicePool {
public:
    enum class Mode { poly, mono, legato };
    std::array<Voice, MaxVoices> voices;

    void setMode(Mode m) noexcept { if (m != mode_) { mode_ = m; releaseAll(); } }
    void setPolyphony(int n) noexcept { limit_ = n < 1 ? 1 : n > MaxVoices ? MaxVoices : n; }

    // Feeds one event. Controllers other than the sustain pedal are left to the instrument.
    void handle(const Event& e) noexcept {
        switch (e.type) {
            case Event::Type::noteOn: noteOn(e.pitch, e.value, e.noteId); break;
            case Event::Type::noteOff: noteOff(e.pitch, e.noteId); break;
            case Event::Type::control:
                if (e.pitch == 64) pedal(e.value >= 0.5f);
                break;
            case Event::Type::allNotesOff: releaseAll(); break;
            case Event::Type::allSoundOff: killAll(); break;
            case Event::Type::pitchBend:
            case Event::Type::pressure: break;
        }
    }
    void killAll() noexcept {
        for (int i = 0; i < MaxVoices; ++i) { voices[idx(i)].kill(); slots_[idx(i)] = {}; }
        held_ = 0;
        pedal_ = false;
    }
    void releaseAll() noexcept {
        for (int i = 0; i < MaxVoices; ++i)
            if (slots_[idx(i)].down || slots_[idx(i)].sustained) { voices[idx(i)].release(); slots_[idx(i)].down = slots_[idx(i)].sustained = false; }
        held_ = 0;
        pedal_ = false;
    }
    int activeCount() const noexcept {
        int n = 0;
        for (const auto& v : voices) n += v.active() ? 1 : 0;
        return n;
    }

private:
    struct Slot { int pitch = -1; std::uint32_t noteId = 0; std::uint32_t age = 0; bool down = false, sustained = false; };
    struct Held { std::uint8_t pitch; float velocity; std::uint32_t noteId; };
    static constexpr std::size_t idx(int i) noexcept { return static_cast<std::size_t>(i); }

    void begin(int i, int pitch, float velocity, std::uint32_t noteId, bool legato) noexcept {
        slots_[idx(i)] = {pitch, noteId, ++clock_, true, false};
        voices[idx(i)].start(pitch, velocity, legato);
    }
    void noteOn(int pitch, float velocity, std::uint32_t noteId) noexcept {
        if (mode_ != Mode::poly) {
            if (held_ == static_cast<int>(stack_.size())) { for (int i = 1; i < held_; ++i) stack_[idx(i - 1)] = stack_[idx(i)]; --held_; }
            const bool wasHeld = held_ > 0;
            stack_[idx(held_++)] = {static_cast<std::uint8_t>(pitch), velocity, noteId};
            begin(0, pitch, velocity, noteId, mode_ == Mode::legato && wasHeld && voices[0].active());
            return;
        }
        int best = -1;
        for (int i = 0; i < limit_ && best < 0; ++i)
            if (!voices[idx(i)].active()) best = i;
        if (best < 0) {   // steal: released voices first, then the quietest, then the oldest
            float bestScore = 1.0e9f;
            for (int i = 0; i < limit_; ++i) {
                const float score = voices[idx(i)].loudness() + (slots_[idx(i)].down || slots_[idx(i)].sustained ? 10.0f : 0.0f) - 1.0e-6f * static_cast<float>(clock_ - slots_[idx(i)].age);
                if (score < bestScore) { bestScore = score; best = i; }
            }
        }
        begin(best, pitch, velocity, noteId, false);
    }
    void noteOff(int pitch, std::uint32_t noteId) noexcept {
        const auto matches = [&](int p, std::uint32_t id) { return p == pitch && (noteId == 0 || id == 0 || id == noteId); };
        if (mode_ != Mode::poly) {
            int found = -1;
            for (int i = held_ - 1; i >= 0 && found < 0; --i)
                if (matches(stack_[idx(i)].pitch, stack_[idx(i)].noteId)) found = i;
            if (found < 0) return;
            const bool wasTop = found == held_ - 1;
            for (int i = found + 1; i < held_; ++i) stack_[idx(i - 1)] = stack_[idx(i)];
            --held_;
            if (!wasTop) return;
            if (held_ > 0) { const Held& h = stack_[idx(held_ - 1)]; begin(0, h.pitch, h.velocity, h.noteId, true); }
            else lift(0);
            return;
        }
        int oldest = -1;   // the same key may sound twice: release the older one
        for (int i = 0; i < MaxVoices; ++i)
            if (slots_[idx(i)].down && matches(slots_[idx(i)].pitch, slots_[idx(i)].noteId) && (oldest < 0 || slots_[idx(i)].age < slots_[idx(oldest)].age)) oldest = i;
        if (oldest >= 0) lift(oldest);
    }
    void lift(int i) noexcept {
        slots_[idx(i)].down = false;
        if (pedal_) slots_[idx(i)].sustained = true;
        else voices[idx(i)].release();
    }
    void pedal(bool on) noexcept {
        pedal_ = on;
        if (on) return;
        for (int i = 0; i < MaxVoices; ++i)
            if (slots_[idx(i)].sustained) { slots_[idx(i)].sustained = false; voices[idx(i)].release(); }
    }

    std::array<Slot, MaxVoices> slots_{};
    std::array<Held, 32> stack_{};
    int held_ = 0, limit_ = MaxVoices;
    std::uint32_t clock_ = 0;
    Mode mode_ = Mode::poly;
    bool pedal_ = false;
};

}  // namespace bitlody::dsp
