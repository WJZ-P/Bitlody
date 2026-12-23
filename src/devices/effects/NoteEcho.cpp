// "note_echo": repeats notes in time with the song, softer each time and, if wanted, at another pitch.
//
// visuals.values[0] = number of repeats that the last note gets
#include "devices/effects/NoteEffect.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bitlody::fx {

namespace {

class NoteEcho final : public NoteEffect {
public:
    enum { kTime, kRepeats, kDecay, kGate, kTranspose, kOriginal, kCount };

private:
    void begin() noexcept override { setTail((whole(kRepeats) + 1) * kLengthChoice.beats(whole(kTime)) * 60.0 / info().bpm); }

    void press(const Key& key) noexcept override {
        if (on(kOriginal)) notes.add(noteOf(key));
        const double time = kLengthChoice.beats(whole(kTime)) / beatsPerFrame();
        int repeats = 0;
        for (int i = 1; i <= whole(kRepeats); ++i) {
            NotePlayer::Note n = noteOf(key);
            n.velocity = key.velocity * std::pow(1.0f - param(kDecay) * 0.01f, static_cast<float>(i));
            const int pitch = key.pitch + i * whole(kTranspose);
            if (n.velocity < 1.0f / 127.0f || pitch < 0 || pitch > 127) break;
            n.start = key.time + std::max<std::int64_t>(1, std::llround(i * time));
            n.end = n.start + std::max<std::int64_t>(1, std::llround(param(kGate) * 0.01 * time));
            n.pitch = static_cast<std::uint8_t>(pitch);
            n.yields = true;            // must not cut off a note that is still held
            if (!notes.add(n)) break;
            ++repeats;
        }
        show(0, static_cast<float>(repeats));
    }

    void release(const Key& key, std::int64_t time) noexcept override {
        notes.release(key.press, time);
        notes.shorten(key.press, time - key.time);      // the repeats are never longer than the note itself
    }
};

}  // namespace

void addNoteEcho(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::noteEffect, kNotes, "note_echo", "music-notes-simple", "Note echo", "音符回声",
        "Repeats each note as new notes, so that the instrument plays the echoes itself. Unlike an audio delay they can climb or fall in pitch and pass through the effects behind it.");
    using D = NoteEcho;
    Params p(s, D::kCount);
    p[D::kTime] = kLengthChoice.param("time", "Time", "时间", "1/8").in("Echo", "回声").tip("Time between the repeats: T is a triplet, D dotted.");
    p[D::kRepeats] = ParamSpec::whole("repeats", "Repeats", "次数", 1, 16, 3).in("Echo", "回声").tip("Number of repeats.");
    p[D::kDecay] = ParamSpec::percent("decay", "Decay", "衰减", 30, 0, 90).in("Echo", "回声").tip("Each repeat is this much softer than the one before.");
    p[D::kGate] = ParamSpec::percent("gate", "Gate", "门限", 80, 5, 100).in("Notes", "音符").tip("Longest length of the repeats compared to the time between them. Short notes stay short.");
    p[D::kTranspose] = ParamSpec::whole("transpose", "Transpose", "移调", -12, 12, 0, "st").in("Notes", "音符").tip("Each repeat moves by this many semitones.");
    p[D::kOriginal] = ParamSpec::toggle("original", "Original", "原音", true).in("Notes", "音符").tip("Whether the note itself is played too.");

    const auto time = [](const char* name) { return kLengthChoice.at(name); };
    addPreset(s, "Eighth echo", "八分回声", kNotes, {});
    addPreset(s, "Dotted echo", "附点回声", kNotes, {{"time", time("1/8D")}, {"repeats", 4}});
    addPreset(s, "Octave ladder", "八度阶梯", kNotes, {{"time", time("1/16")}, {"transpose", 12}, {"decay", 20}});
    addPreset(s, "Falling fifths", "五度下落", kNotes, {{"time", time("1/8T")}, {"transpose", -7}, {"repeats", 4}, {"decay", 25}});
    addPreset(s, "Roll", "滚奏", kNotes, {{"time", time("1/32")}, {"repeats", 7}, {"decay", 12}, {"gate", 60}});
    addPreset(s, "Single slap", "单次拍回", kNotes, {{"time", time("1/16")}, {"repeats", 1}, {"decay", 45}});
    addDevice<NoteEcho>(list, std::move(s));
}

}  // namespace bitlody::fx
