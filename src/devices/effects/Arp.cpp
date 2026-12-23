// "arp": plays the notes of a held chord one after the other.
//
// While the song plays, the steps are counted from its beginning, so every playback gives the same notes.
// While it is stopped, the first key starts the clock. A step sounds kSettle frames after its place in
// the song, because the start of a note can be rounded to the frame after it. Keys that come a little late, as
// played by hand, still get the step that they were meant for.
//
// visuals.values[0] = step of the pattern that sounded last, 0..63
// visuals.values[1] = its pitch, or -1 for a rest
// visuals.values[2] = number of notes in the chord
#include "devices/effects/ArpPattern.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/NoteEffect.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"
#include "core/Types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>

namespace bitlody::fx {

namespace {

constexpr int kSettle = 2;
constexpr double kLatestPart = 0.25, kLatestMs = 40.0;     // how late a key may be: part of a step, and milliseconds

enum class Order { up, down, upDown, downUp, played, random, chord };
enum class Velocity { played, fixed, accents };

class Arp final : public NoteEffect {
public:
    enum { kOrder, kRate, kOctaves, kRestart, kHold, kGate, kSwing, kVelocityMode, kVelocity, kCount };

    void setState(const Json& state, const DeviceHost& host) override { pattern_.publish(std::make_unique<const ArpPattern>(parseArpPattern(state, host.report))); }

private:
    struct Member {
        Key key;
        bool down = true;           // false: the key was lifted, but "hold" keeps the note
    };

    void clear() noexcept override {
        size_ = 0;
        free_ = 0.0;
        next_ = 0;
        located_ = false;
        catchUp_ = missedValid_ = false;
        newChord_ = true;
        first_ = 0;
        show(1, -1.0f);
    }

    void update() noexcept override {
        const double length = kRateChoice.beats(whole(kRate));
        if (length != length_) located_ = false;
        length_ = length;
        swing_ = param(kSwing) * 0.005;             // 100 % delays every second step by half a step
        if (!on(kHold)) keepIf([](const Member& m) { return m.down; });
        setTail(on(kHold) ? 1.0e6 : 0.0);           // held notes go on for ever
    }

    template <class Keep>
    void keepIf(Keep&& keep) noexcept {
        size_ = static_cast<int>(std::remove_if(chord_.begin(), chord_.begin() + size_, [&](const Member& m) { return !keep(m); }) - chord_.begin());
    }

    // ---------------------------------------------------------------------------------- the clock
    double placeOf(std::int64_t step) const noexcept { return (static_cast<double>(step) + (floorMod(step, 2) == 1 ? swing_ : 0.0)) * length_; }
    // Frame of a step, counted from the start of the block. The extra 0.0001 keeps places exactly between
    // two frames from being rounded differently depending on how the song was cut into blocks.
    std::int64_t frameOf(std::int64_t step) const noexcept { return static_cast<std::int64_t>(std::floor((placeOf(step) - beat_) / beatsPerFrame() + 0.5001)); }

    void begin() noexcept override {
        if (const ArpPattern* p = pattern_.current(); p != nullptr && p != used_) {
            used_ = p;
            played_[0] = 0;
            for (int i = 0; i < p->count; ++i) played_[at(i + 1)] = played_[at(i)] + (p->steps[at(i)].velocity > 0.0f ? 1 : 0);
        }
        beat_ = info().playing ? info().beat : free_;
        // The song continues, or it jumped.
        if (std::abs(beat_ - free_) > 8.0 * beatsPerFrame()) located_ = false;
        if (!located_) locate();
        free_ = beat_ + info().frames * beatsPerFrame();
    }

    void locate() noexcept {
        next_ = static_cast<std::int64_t>(std::floor(beat_ / length_)) - 1;
        while (frameOf(next_) + kSettle < 0) ++next_;
        located_ = true;
        missedValid_ = catchUp_ = false;
    }

    void until(int frame) noexcept override {
        if (catchUp_ && now() + frame > catchTime_) {       // everything that was pressed together is there now
            catchUp_ = false;
            sound(missed_, catchTime_);
        }
        for (std::int64_t f = frameOf(next_) + kSettle; f < frame; f = frameOf(++next_) + kSettle) {
            missedValid_ = size_ == 0;
            missed_ = next_;
            missedTime_ = now() + f;
            if (size_ > 0) sound(next_, now() + std::max<std::int64_t>(0, f));
        }
    }

    // ----------------------------------------------------------------------------------- the keys
    void press(const Key& key) noexcept override {
        const bool anyDown = std::any_of(chord_.begin(), chord_.begin() + size_, [](const Member& m) { return m.down; });
        if (!anyDown) {
            if (!info().playing && size_ == 0) {            // played by hand while the song is stopped: start right now
                beat_ = -static_cast<double>(key.time - now()) * beatsPerFrame();
                free_ = beat_ + info().frames * beatsPerFrame();
                next_ = 0;
                missedValid_ = false;
            }
            size_ = 0;                                      // a new chord replaces the one on hold
            newChord_ = true;
        }
        if (size_ == static_cast<int>(chord_.size())) return;
        chord_[at(size_++)] = {key, true};
        const double latest = std::min(kLatestPart * length_ / beatsPerFrame(), kLatestMs * 0.001 * info().sampleRate);
        if (missedValid_ && !catchUp_ && static_cast<double>(key.time - missedTime_) <= latest) {
            catchUp_ = true;
            catchTime_ = key.time;
        }
        missedValid_ = false;
    }

    void release(const Key& key, std::int64_t) noexcept override {
        for (int i = 0; i < size_; ++i)
            if (chord_[at(i)].key.press == key.press) chord_[at(i)].down = false;
        if (!on(kHold)) keepIf([](const Member& m) { return m.down; });
    }

    void silence(bool songOnly) noexcept override {
        keepIf([&](const Member& m) { return songOnly && m.down && m.key.noteId == 0; });
        catchUp_ = false;
    }

    // -------------------------------------------------------------------------------- the sequence
    static std::size_t at(int i) noexcept { return static_cast<std::size_t>(i); }

    void sound(std::int64_t step, std::int64_t time) noexcept {
        if (newChord_) first_ = step;
        newChord_ = false;
        if (size_ == 0 || used_ == nullptr) return;
        // Place in the pattern, and how many notes have been played before.
        const std::int64_t counted = whole(kRestart) == 0 ? step - first_ : step;
        const int place = static_cast<int>(floorMod(counted, used_->count));
        const ArpStep& pattern = used_->steps[at(place)];
        show(0, static_cast<float>(place));
        show(1, -1.0f);
        show(2, static_cast<float>(size_));
        if (pattern.velocity <= 0.0f) return;
        const std::int64_t index = floorDiv(counted, used_->count) * played_[at(used_->count)] + played_[at(place)];

        const auto order = static_cast<Order>(whole(kOrder));
        std::array<Member, kMaxChord> sorted = chord_;
        if (order != Order::played)
            std::sort(sorted.begin(), sorted.begin() + size_, [](const Member& a, const Member& b) { return a.key.pitch != b.key.pitch ? a.key.pitch < b.key.pitch : a.key.press < b.key.press; });
        const int octaves = whole(kOctaves);
        if (order == Order::chord) {
            const int octave = static_cast<int>(floorMod(index, octaves));
            for (int i = 0; i < size_; ++i) playNote(sorted[at(i)].key, 12 * octave, pattern, step, time);
            return;
        }
        const int total = size_ * octaves, turn = std::max(1, 2 * total - 2);
        int n = 0;
        switch (order) {
            case Order::up:
            case Order::played: n = static_cast<int>(floorMod(index, total)); break;
            case Order::down: n = total - 1 - static_cast<int>(floorMod(index, total)); break;
            case Order::upDown: n = static_cast<int>(floorMod(index, turn)); n = n < total ? n : turn - n; break;
            case Order::downUp: n = static_cast<int>(floorMod(index, turn)); n = total - 1 - (n < total ? n : turn - n); break;
            case Order::random: n = std::min(total - 1, static_cast<int>(hashUnit(static_cast<std::uint64_t>(step), 77) * static_cast<float>(total))); break;
            case Order::chord: break;
        }
        playNote(sorted[at(n % size_)].key, 12 * (n / size_), pattern, step, time);
    }

    void playNote(const Key& key, int shift, const ArpStep& pattern, std::int64_t step, std::int64_t time) noexcept {
        const int pitch = key.pitch + shift + pattern.pitch;
        if (pitch < 0 || pitch > 127) return;
        float velocity = key.velocity;
        const auto mode = static_cast<Velocity>(whole(kVelocityMode));
        if (mode != Velocity::played) velocity = param(kVelocity) / 127.0f;
        if (mode == Velocity::accents && std::abs(placeOf(step) - std::round(placeOf(step))) > 1.0e-6) velocity *= 0.6f;      // loud on the beat
        NotePlayer::Note n = noteOf(key);
        n.start = time;
        n.end = time + std::max<std::int64_t>(1, std::llround(param(kGate) * 0.01 * static_cast<double>(pattern.length) * length_ / beatsPerFrame()));
        n.velocity = std::clamp(velocity * pattern.velocity, 1.0f / 127.0f, 1.0f);
        n.pitch = static_cast<std::uint8_t>(pitch);
        notes.add(n);
        show(1, static_cast<float>(pitch));
    }

    static constexpr int kMaxChord = 64;
    std::array<Member, kMaxChord> chord_;       // in the order in which the keys went down
    int size_ = 0;
    bool newChord_ = true;                      // the next step is the first one of a chord
    std::int64_t first_ = 0;                    // step at which the chord began

    double length_ = 0.25, swing_ = 0.0;        // of a step, in quarter notes; and as a part of it
    double beat_ = 0.0, free_ = 0.0;            // at the start of this block, and expected for the next one
    std::int64_t next_ = 0;                     // the step that comes next
    bool located_ = false;

    std::int64_t missed_ = 0, missedTime_ = 0, catchTime_ = 0;      // a step that found no keys
    bool missedValid_ = false, catchUp_ = false;

    Handover<ArpPattern> pattern_;
    const ArpPattern standard_;                 // until the first setState()
    const ArpPattern* used_ = &standard_;
    std::array<int, ArpPattern::kMaxSteps + 1> played_{0, 1};       // notes in the pattern before each step
};

}  // namespace

void addArp(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::noteEffect, kNotes, "arp", "steps", "Arpeggiator", "琶音器",
        "Plays the notes of a chord one after the other in time with the song: the classic console trick to fake chords, and the engine of trance and synth-pop. "
        "Hold a chord on the track and put this in front of the instrument.");
    s.stateHelp = "{\"steps\": [1, 0, 0.6, {\"vel\": 0.8, \"pitch\": 12, \"length\": 2}]}: optional rhythm of up to 64 steps that repeats. A number is the velocity 0..1 of a step, 0 is a rest; "
                  "an object can also transpose the step in semitones and stretch the gate. Leave it out to play every step.";
    using A = Arp;
    Params p(s, A::kCount);
    p[A::kOrder] = ParamSpec::choice("order", "Order", "顺序", {"up", "down", "up-down", "down-up", "as played", "random", "chord"}, 0, {"上行", "下行", "上下", "下上", "按弹奏顺序", "随机", "和弦"}).in("Notes", "音符")
                       .tip("Order in which the notes of the chord are played. Chord plays all of them at every step.");
    p[A::kRate] = kRateChoice.param("rate", "Rate", "速率", "1/16").in("Rhythm", "节奏").tip("Length of a step: T is a triplet, D dotted. 1/64 is the fast chip arpeggio.");
    p[A::kOctaves] = ParamSpec::whole("octaves", "Octaves", "八度", 1, 4, 1).in("Notes", "音符").tip("Repeats the notes in this many octaves.");
    p[A::kRestart] = ParamSpec::choice("restart", "Restart", "重新开始", {"with chords", "never"}, 0, {"随和弦", "从不"}).in("Notes", "音符").tip("Whether each new chord starts the sequence from the beginning, or the song position alone decides.");
    p[A::kHold] = ParamSpec::toggle("hold", "Hold", "保持", false).in("Notes", "音符").tip("Goes on after the keys are lifted, until the next chord or the end of the song.");
    p[A::kGate] = ParamSpec::percent("gate", "Gate", "门限", 60, 5, 200).in("Rhythm", "节奏").tip("Length of the notes compared to a step. Short is crisp, 100 % and more is connected.");
    p[A::kSwing] = ParamSpec::percent("swing", "Swing", "摇摆", 0).in("Rhythm", "节奏").tip("Delays every second step. 67 % is a triplet feel.");
    p[A::kVelocityMode] = ParamSpec::choice("velocity_mode", "Velocity", "力度方式", {"as played", "fixed", "accents"}, 0, {"按弹奏", "固定", "重音"}).in("Velocity", "力度").tip("As played keeps the velocity of the keys; accents are loud on each beat and softer in between.");
    p[A::kVelocity] = ParamSpec::whole("velocity", "Level", "力度", 1, 127, 100).in("Velocity", "力度").tip("Velocity for fixed and for the accents.");

    const auto rate = [](const char* name) { return kRateChoice.at(name); };
    const auto steps = [](Json list) { Json state = Json::object(); state["steps"] = std::move(list); return state; };
    addPreset(s, "Sixteenths up", "十六分上行", kNotes, {});
    addPreset(s, "Chip chord", "芯片和弦", kNotes, {{"rate", rate("1/64")}, {"gate", 100}});
    addPreset(s, "Bouncing eighths", "弹跳八分", kNotes, {{"rate", rate("1/8")}, {"order", 2}, {"gate", 45}, {"swing", 30}});
    addPreset(s, "Trance", "出神", kNotes, {{"order", 0}, {"octaves", 2}, {"gate", 50}, {"velocity_mode", 2}, {"velocity", 115}});
    addPreset(s, "Triplet rain", "三连雨点", kNotes, {{"rate", rate("1/8T")}, {"order", 3}, {"octaves", 2}, {"gate", 70}});
    addPreset(s, "Random sparkle", "随机闪光", kNotes, {{"order", 5}, {"octaves", 3}, {"gate", 35}});
    addPreset(s, "Offbeat stabs", "反拍和弦", kNotes, {{"order", 6}, {"rate", rate("1/8")}, {"gate", 55}}, steps(Json::array({0, 1})));
    addPreset(s, "Gallop", "奔马", kNotes, {{"gate", 60}}, steps(Json::array({1, 0, 0.7, 0.85})));
    addPreset(s, "Synth-pop bass", "合成流行贝斯", kNotes, {{"gate", 65}, {"velocity_mode", 2}}, steps(Json::array({1, 0.7, Json::object({{"vel", 0.9}, {"pitch", 12}}), 0.7})));
    addDevice<Arp>(list, std::move(s));
}

}  // namespace bitlody::fx
