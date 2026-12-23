// "humanize": small irregularities in time and velocity, as a person plays them, and notes that are left
// out by chance. Decisions depend only on the place in the song and on the pitch, so every playback
// sounds the same.
//
// visuals.values[0] = delay of the last note, ms
// visuals.values[1] = change of its velocity, -1..1
#include "devices/effects/EffectCurves.h"
#include "devices/effects/NoteEffect.h"
#include "devices/effects/Registry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bitlody::fx {

namespace {

class Humanize final : public NoteEffect {
public:
    enum { kTiming, kVelocity, kChance, kVariation, kCount };

private:
    void press(const Key& key) noexcept override {
        // Played live there is no place in the song: the count of the notes takes over.
        const auto place = info().playing ? static_cast<std::uint64_t>(std::llround(beatAt(key.time) * 960.0)) : static_cast<std::uint64_t>(key.press);
        const std::uint64_t seed = place * 131 + key.pitch;
        const auto chance = [&](std::uint64_t what) { return hashUnit(seed, static_cast<std::uint64_t>(whole(kVariation)) * 8 + what); };
        if (chance(0) * 100.0f >= param(kChance)) return;
        const double delay = static_cast<double>(param(kTiming)) * static_cast<double>(chance(1));
        const float change = param(kVelocity) * 0.01f * (2.0f * chance(2) - 1.0f);
        NotePlayer::Note n = noteOf(key, framesFor(delay));
        n.velocity = std::clamp(key.velocity * (1.0f + change), 1.0f / 127.0f, 1.0f);
        notes.add(n);
        show(0, static_cast<float>(delay));
        show(1, change);
    }
};

}  // namespace

void addHumanize(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::noteEffect, kNotes, "humanize", "hand", "Humanize", "人性化",
        "Makes programmed notes less perfect: slightly late, slightly softer or louder, now and then left out. A little brings hi-hats, pianos and strings to life.");
    using D = Humanize;
    Params p(s, D::kCount);
    p[D::kTiming] = ParamSpec::linear("timing", "Timing", "时间", 0, 60, 8, "ms").in("Feel", "感觉").tip("Notes come up to this much late. Never early, because that would need latency.");
    p[D::kVelocity] = ParamSpec::percent("velocity", "Velocity", "力度", 12).in("Feel", "感觉").tip("The velocity changes by up to this much in both directions.");
    p[D::kChance] = ParamSpec::percent("chance", "Chance", "概率", 100).in("Feel", "感觉").tip("How likely each note is played.");
    p[D::kVariation] = ParamSpec::whole("variation", "Variation", "变体", 1, 32, 1).in("Feel", "感觉").tip("Another number gives another performance. The same number always gives the same one.");

    addPreset(s, "Subtle", "细微", kNotes, {});
    addPreset(s, "Relaxed", "放松", kNotes, {{"timing", 22}, {"velocity", 20}});
    addPreset(s, "Only dynamics", "只变力度", kNotes, {{"timing", 0}, {"velocity", 30}});
    addPreset(s, "Drunk", "微醺", kNotes, {{"timing", 50}, {"velocity", 35}});
    addPreset(s, "Half the notes", "一半的音符", kNotes, {{"timing", 0}, {"velocity", 10}, {"chance", 50}});
    addDevice<Humanize>(list, std::move(s));
}

}  // namespace bitlody::fx
