// "scale": moves every note into a key, and melodies along it.
//
// visuals.values[0] and [1] = pitch of the last key and what it became, -1 = left out
#include "devices/effects/NoteEffect.h"
#include "devices/effects/Registry.h"
#include "devices/effects/ScaleTable.h"

#include <cstdint>

namespace bitlody::fx {

namespace {

enum class Outside { nearest, up, down, leaveOut };

class ScaleEffect final : public NoteEffect {
public:
    enum { kRoot, kScale, kOutside, kShift, kOctave, kCount };

private:
    void press(const Key& key) noexcept override {
        const int scale = whole(kScale), root = whole(kRoot);
        const auto outside = static_cast<Outside>(whole(kOutside));
        int pitch = key.pitch;
        const bool dropped = outside == Outside::leaveOut && !scales_.contains(scale, root, pitch);
        if (!dropped) {
            pitch = outside == Outside::up ? scales_.above(scale, root, pitch) : outside == Outside::down ? scales_.below(scale, root, pitch) : scales_.nearest(scale, root, pitch);
            pitch = scales_.shift(scale, root, pitch, whole(kShift)) + 12 * whole(kOctave);
            while (pitch > 127) pitch -= 12;
            while (pitch < 0) pitch += 12;
            NotePlayer::Note n = noteOf(key);
            n.pitch = static_cast<std::uint8_t>(pitch);
            notes.add(n);
        }
        show(0, static_cast<float>(key.pitch));
        show(1, dropped ? -1.0f : static_cast<float>(pitch));
    }

    const ScaleTable scales_;
};

}  // namespace

void addScale(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::noteEffect, kNotes, "scale", "magnet-straight", "Scale", "音阶",
        "Keeps every note in a key: play anything and it fits. Shift moves a melody along the scale, which turns a copy of it into a second voice in thirds or sixths.");
    using D = ScaleEffect;
    Params p(s, D::kCount);
    p[D::kRoot] = rootParam("root").in("Key", "调").tip("Root of the key.");
    p[D::kScale] = scaleParam("scale").in("Key", "调").tip("Scale of the key.");
    p[D::kOutside] = ParamSpec::choice("outside", "Outside", "调外音", {"nearest", "up", "down", "leave out"}, 0, {"最近", "向上", "向下", "去掉"}).in("Key", "调").tip("What happens to notes that are not in the scale.");
    p[D::kShift] = ParamSpec::whole("shift", "Shift", "移动", -14, 14, 0).in("Move", "移动").tip("Moves the notes along the scale by this many steps: 2 is a third, 5 a sixth.");
    p[D::kOctave] = ParamSpec::whole("octave", "Octave", "八度", -4, 4, 0).in("Move", "移动").tip("Moves the notes by octaves.");

    addPreset(s, "C major", "C 大调", kNotes, {});
    addPreset(s, "A minor", "A 小调", kNotes, {{"root", 9}, {"scale", scaleValue("minor")}});
    addPreset(s, "Minor pentatonic", "小调五声", kNotes, {{"root", 9}, {"scale", scaleValue("minor_pentatonic")}});
    addPreset(s, "Hirajoshi", "平调子", kNotes, {{"root", 9}, {"scale", scaleValue("hirajoshi")}});
    addPreset(s, "Third above", "上三度", kNotes, {{"shift", 2}});
    addPreset(s, "Sixth below", "下六度", kNotes, {{"shift", -5}});
    addPreset(s, "Only notes of the key", "只留调内音", kNotes, {{"outside", 3}});
    addDevice<ScaleEffect>(list, std::move(s));
}

}  // namespace bitlody::fx
