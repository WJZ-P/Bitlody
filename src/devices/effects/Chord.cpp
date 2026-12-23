// "chord": plays a whole chord for every key.
//
// visuals.values[0..7] = pitches of the chord that was played last, lowest first, -1 = unused
#include "devices/effects/NoteEffect.h"
#include "devices/effects/Registry.h"
#include "devices/effects/ScaleTable.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::fx {

namespace {

// Notes above the root, in steps of the scale or in semitones. The first five fit any key.
struct ChordShape {
    const char* name;
    const char* nameZh;
    bool inScale;
    int count;
    std::array<int, 5> notes;
};
constexpr std::array<ChordShape, 24> kShapes = {{
    {"triad in key", "调内三和弦", true, 3, {0, 2, 4}},
    {"seventh in key", "调内七和弦", true, 4, {0, 2, 4, 6}},
    {"ninth in key", "调内九和弦", true, 5, {0, 2, 4, 6, 8}},
    {"sus4 in key", "调内挂四", true, 3, {0, 3, 4}},
    {"sixth in key", "调内六和弦", true, 4, {0, 2, 4, 5}},
    {"octave", "八度", false, 2, {0, 12}},
    {"fifth", "五度", false, 2, {0, 7}},
    {"major", "大三和弦", false, 3, {0, 4, 7}},
    {"minor", "小三和弦", false, 3, {0, 3, 7}},
    {"diminished", "减三和弦", false, 3, {0, 3, 6}},
    {"augmented", "增三和弦", false, 3, {0, 4, 8}},
    {"sus2", "挂二", false, 3, {0, 2, 7}},
    {"sus4", "挂四", false, 3, {0, 5, 7}},
    {"major 6", "大六和弦", false, 4, {0, 4, 7, 9}},
    {"minor 6", "小六和弦", false, 4, {0, 3, 7, 9}},
    {"major 7", "大七和弦", false, 4, {0, 4, 7, 11}},
    {"minor 7", "小七和弦", false, 4, {0, 3, 7, 10}},
    {"dominant 7", "属七和弦", false, 4, {0, 4, 7, 10}},
    {"half-diminished 7", "半减七和弦", false, 4, {0, 3, 6, 10}},
    {"add 9", "加九和弦", false, 4, {0, 4, 7, 14}},
    {"minor add 9", "小加九和弦", false, 4, {0, 3, 7, 14}},
    {"major 9", "大九和弦", false, 5, {0, 4, 7, 11, 14}},
    {"minor 9", "小九和弦", false, 5, {0, 3, 7, 10, 14}},
    {"custom", "自定义", false, 1, {0}},
}};
constexpr int kCustom = static_cast<int>(kShapes.size()) - 1;

constexpr double shapeCalled(std::string_view name) noexcept {      // value of the parameter, for presets
    for (std::size_t i = 0; i < kShapes.size(); ++i)
        if (name == kShapes[i].name) return static_cast<double>(i);
    return 0.0;
}

class ChordEffect final : public NoteEffect {
public:
    enum { kShape, kRoot, kScale, kAdd1, kAdd2, kAdd3, kAdd4, kInversion, kSpread, kBass, kStrum, kDirection, kVelocity, kCount };

private:
    void clear() noexcept override {
        downwards_ = false;
        for (std::size_t i = 0; i < kMaxNotes; ++i) show(i, -1.0f);
    }

    void press(const Key& key) noexcept override {
        const ChordShape& shape = kShapes[static_cast<std::size_t>(whole(kShape))];
        std::array<int, kMaxNotes> pitches{};
        int count = 0;
        // A key outside of the scale plays the chord of the closest note in it.
        const int base = shape.inScale ? scales_.nearest(whole(kScale), whole(kRoot), key.pitch) : key.pitch;
        for (int i = 0; i < shape.count; ++i) {
            const int note = shape.notes[static_cast<std::size_t>(i)];
            pitches[static_cast<std::size_t>(count++)] = shape.inScale ? scales_.shift(whole(kScale), whole(kRoot), base, note) : base + note;
        }
        if (whole(kShape) == kCustom)
            for (const int add : {kAdd1, kAdd2, kAdd3, kAdd4})
                if (whole(add) != 0) pitches[static_cast<std::size_t>(count++)] = base + whole(add);
        std::sort(pitches.begin(), pitches.begin() + count);

        for (int i = 0; i < whole(kInversion); ++i) {       // the lowest note moves on top
            pitches[0] += 12;
            std::sort(pitches.begin(), pitches.begin() + count);
        }
        // Open: the second note goes up an octave. Wide: every second one does.
        const int spread = whole(kSpread);
        for (int i = 1; i < count; i += 2)
            if (spread == 2 || (spread == 1 && i == 1)) pitches[static_cast<std::size_t>(i)] += 12;
        if (whole(kBass) > 0) pitches[static_cast<std::size_t>(count++)] = base - 12 * whole(kBass);
        std::sort(pitches.begin(), pitches.begin() + count);
        count = static_cast<int>(std::unique(pitches.begin(), pitches.begin() + count) - pitches.begin());

        const bool down = whole(kDirection) == 1 || (whole(kDirection) == 2 && downwards_);
        downwards_ = !down;
        for (int i = 0; i < count; ++i) {
            const int pitch = pitches[static_cast<std::size_t>(i)];
            if (pitch < 0 || pitch > 127) continue;
            NotePlayer::Note n = noteOf(key, framesFor(param(kStrum)) * (down ? count - 1 - i : i));
            n.pitch = static_cast<std::uint8_t>(pitch);
            if (pitch != key.pitch) n.velocity = std::clamp(key.velocity * param(kVelocity) * 0.01f, 1.0f / 127.0f, 1.0f);
            notes.add(n);
        }
        for (int i = 0; i < kMaxNotes; ++i) show(static_cast<std::size_t>(i), i < count ? static_cast<float>(pitches[static_cast<std::size_t>(i)]) : -1.0f);
    }

    static constexpr int kMaxNotes = 8;
    const ScaleTable scales_;
    bool downwards_ = false;        // direction of the next strum when it alternates
};

}  // namespace

void addChord(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::noteEffect, kNotes, "chord", "stack", "Chord", "和弦",
        "Turns single notes into chords. \"In key\" shapes stay inside a scale, so one finger plays a whole progression; the others are fixed. "
        "Put it in front of an arpeggiator for instant patterns.");
    using C = ChordEffect;
    Params p(s, C::kCount);
    std::vector<std::string> names, namesZh;
    for (const auto& shape : kShapes) {
        names.emplace_back(shape.name);
        namesZh.emplace_back(shape.nameZh);
    }
    p[C::kShape] = ParamSpec::choice("chord", "Chord", "和弦", std::move(names), 0, std::move(namesZh)).in("Chord", "和弦").tip("Shape of the chord. The ones in key follow root and scale.");
    p[C::kRoot] = rootParam("root").in("Key", "调").tip("Root of the key, for the chords in key.");
    p[C::kScale] = scaleParam("scale").in("Key", "调").tip("Scale of the key, for the chords in key.");
    p[C::kAdd1] = ParamSpec::whole("add_1", "Add 1", "附加 1", -24, 24, 4, "st").in("Custom", "自定义").tip("Interval of a note in a custom chord. 0 adds nothing.");
    p[C::kAdd2] = ParamSpec::whole("add_2", "Add 2", "附加 2", -24, 24, 7, "st").in("Custom", "自定义").tip("Interval of a note in a custom chord. 0 adds nothing.");
    p[C::kAdd3] = ParamSpec::whole("add_3", "Add 3", "附加 3", -24, 24, 0, "st").in("Custom", "自定义").tip("Interval of a note in a custom chord. 0 adds nothing.");
    p[C::kAdd4] = ParamSpec::whole("add_4", "Add 4", "附加 4", -24, 24, 0, "st").in("Custom", "自定义").tip("Interval of a note in a custom chord. 0 adds nothing.");
    p[C::kInversion] = ParamSpec::whole("inversion", "Inversion", "转位", 0, 4, 0).in("Voicing", "排列").tip("Moves this many of the lowest notes up an octave.");
    p[C::kSpread] = ParamSpec::choice("spread", "Spread", "展开", {"close", "open", "wide"}, 0, {"密集", "开放", "宽广"}).in("Voicing", "排列").tip("Open moves the second note up an octave, wide every second note.");
    p[C::kBass] = ParamSpec::whole("bass", "Bass", "低音", 0, 2, 0, "oct").in("Voicing", "排列").tip("Adds the root this many octaves lower.");
    p[C::kStrum] = ParamSpec::linear("strum", "Strum", "扫弦", 0, 120, 0, "ms").in("Strum", "扫弦").tip("Time between the notes of the chord, like a guitar.");
    p[C::kDirection] = ParamSpec::choice("direction", "Direction", "方向", {"up", "down", "alternate"}, 0, {"向上", "向下", "交替"}).in("Strum", "扫弦").tip("Up starts with the lowest note.");
    p[C::kVelocity] = ParamSpec::percent("velocity", "Added level", "附加力度", 85, 10, 150).in("Voicing", "排列").tip("Velocity of the added notes compared to the key.");

    addPreset(s, "Triads in C major", "C 大调三和弦", kNotes, {});
    addPreset(s, "Sevenths in A minor", "A 小调七和弦", kNotes, {{"chord", shapeCalled("seventh in key")}, {"root", 9}, {"scale", scaleValue("minor")}});
    addPreset(s, "Lush ninths", "丰满九和弦", kNotes, {{"chord", shapeCalled("ninth in key")}, {"spread", 2}, {"strum", 12}});
    addPreset(s, "Power chord", "强力和弦", kNotes, {{"chord", shapeCalled("fifth")}, {"bass", 1}});
    addPreset(s, "Rave stab", "锐舞和弦", kNotes, {{"chord", shapeCalled("minor 7")}, {"inversion", 1}, {"velocity", 100}});
    addPreset(s, "House major", "浩室大和弦", kNotes, {{"chord", shapeCalled("major 9")}, {"inversion", 2}});
    addPreset(s, "Guitar strum", "吉他扫弦", kNotes, {{"spread", 1}, {"bass", 1}, {"strum", 18}, {"direction", 2}});
    addPreset(s, "Octaves", "八度叠加", kNotes, {{"chord", shapeCalled("octave")}, {"velocity", 70}});
    addDevice<ChordEffect>(list, std::move(s));
}

}  // namespace bitlody::fx
