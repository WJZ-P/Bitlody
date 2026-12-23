#pragma once
// Musical time for the effects: note lengths as parameter choices, a clock that follows the song, and
// phases for low frequency oscillators that lock to it.
#include "devices/Device.h"
#include "devices/effects/EffectCurves.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::fx {

// ------------------------------------------------------------------------------------ note lengths
struct NoteLength {
    const char* name;       // T = triplet, D = dotted
    const char* nameZh;
    double beats;
};
inline constexpr std::array<NoteLength, 20> kNoteLengths = {{
    {"1/64", "1/64", 0.0625},      {"1/32T", "1/32 三连", 1.0 / 12}, {"1/32", "1/32", 0.125},      {"1/16T", "1/16 三连", 1.0 / 6},
    {"1/32D", "1/32 附点", 0.1875}, {"1/16", "1/16", 0.25},          {"1/8T", "1/8 三连", 1.0 / 3}, {"1/16D", "1/16 附点", 0.375},
    {"1/8", "1/8", 0.5},           {"1/4T", "1/4 三连", 2.0 / 3},   {"1/8D", "1/8 附点", 0.75},    {"1/4", "1/4", 1.0},
    {"1/2T", "1/2 三连", 4.0 / 3}, {"1/4D", "1/4 附点", 1.5},        {"1/2", "1/2", 2.0},          {"1/2D", "1/2 附点", 3.0},
    {"1/1", "1/1", 4.0},           {"2/1", "2/1", 8.0},             {"4/1", "4/1", 16.0},         {"8/1", "8/1", 32.0},
}};

// A parameter that chooses a note length. Lengths grow to the right; with `fastRight` they shrink, so
// that a rate gets faster to the right like the knob in Hz next to it. `free` puts an entry in front
// that means "use the value in Hz or ms instead".
struct NoteChoice {
    bool fastRight = false;
    bool free = false;

    const NoteLength& entry(int i) const noexcept {   // without the free entry
        const int last = static_cast<int>(kNoteLengths.size()) - 1;
        i = std::clamp(i, 0, last);
        return kNoteLengths[static_cast<std::size_t>(fastRight ? last - i : i)];
    }
    // Length in quarter notes for a parameter value, 0 for "free".
    double beats(int choice) const noexcept { return free && choice <= 0 ? 0.0 : entry(free ? choice - 1 : choice).beats; }
    // Parameter value for a name such as "1/8D"; used by defaults and presets.
    double at(std::string_view name) const noexcept {
        for (int i = 0; i < static_cast<int>(kNoteLengths.size()); ++i)
            if (name == entry(i).name) return i + (free ? 1 : 0);
        return 0.0;
    }
    ParamSpec param(std::string id, std::string name, std::string zh, std::string_view def) const {
        std::vector<std::string> names, namesZh;
        if (free) { names.emplace_back("free"); namesZh.emplace_back("自由"); }
        for (int i = 0; i < static_cast<int>(kNoteLengths.size()); ++i) {
            names.emplace_back(entry(i).name);
            namesZh.emplace_back(entry(i).nameZh);
        }
        return ParamSpec::choice(std::move(id), std::move(name), std::move(zh), std::move(names), static_cast<int>(at(def)), std::move(namesZh));
    }
};
inline constexpr NoteChoice kLengthChoice{false, false}, kFreeLengthChoice{false, true}, kRateChoice{true, false}, kFreeRateChoice{true, true};

// ------------------------------------------------------------------------------------------- clock
// Positions that should fall exactly on a boundary may miss it by a rounding error, which depends on
// how the song was cut into blocks. Everything that asks "which cycle is this?" adds this much first.
inline constexpr double kTinyPhase = 1.0e-9;

// Position in beats. It is the song position while the song plays, and runs on by itself at the song
// tempo while it is stopped, so that synced effects also work while playing live.
class BeatClock {
public:
    void reset(double beat = 0.0) noexcept { beat_ = beat; }
    // Once per block. Returns the position of the first frame.
    double advance(const ProcessInfo& info) noexcept {
        perFrame_ = info.bpm / (60.0 * info.sampleRate);
        const double start = info.playing ? info.beat : beat_;
        beat_ = start + info.frames * perFrame_;
        return start;
    }
    double beatsPerFrame() const noexcept { return perFrame_; }

private:
    double beat_ = 0.0, perFrame_ = 120.0 / (60.0 * 48000.0);
};

// ---------------------------------------------------------------------------------------------- LFO
// Phase of an LFO in cycles since the start of the song (or since the last reset): free running in Hz,
// or locked to the song. Counting whole cycles lets the random shape know which one it is in.
class LfoPhase {
public:
    void reset() noexcept { cycles_ = 0.0; }
    // Once per block. `beats` is the length of a cycle, 0 = free running at `hz`.
    void advance(const ProcessInfo& info, double blockBeat, double beats, double hz) noexcept {
        start_ = beats > 0.0 ? blockBeat / beats : cycles_;
        step_ = beats > 0.0 ? info.bpm / (60.0 * info.sampleRate * beats) : hz / info.sampleRate;
        cycles_ = start_ + info.frames * step_;
    }
    // Position `frame` frames after the start of the block.
    double at(int frame) const noexcept { return start_ + frame * step_ + kTinyPhase; }

private:
    double cycles_ = 0.0, start_ = 0.0, step_ = 0.0;
};

// Value -1..1 at a position in cycles.
inline float lfoAt(LfoShape shape, double cycles) noexcept {
    const double whole = std::floor(cycles);
    return lfoShape(shape, cycles - whole, static_cast<std::int64_t>(whole));
}

inline ParamSpec lfoShapeParam(std::string id, int def) {
    return ParamSpec::choice(std::move(id), "Shape", "波形", {"sine", "triangle", "ramp up", "ramp down", "square", "random"}, def,
                             {"正弦", "三角", "上升锯齿", "下降锯齿", "方波", "随机"});
}

}  // namespace bitlody::fx
