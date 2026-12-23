// "stutter": catches a short slice of the sound and repeats it, at regular places in the song or while
// "hold" is on. Whether a place stutters is decided by chance, but always in the same way for the same
// place in the song.
//
// The input is recorded all the time. During a stutter the output comes from a play head in the
// recording, and every change of the source is a short crossfade between two heads.
//
// visuals.values[0] = 1 while it stutters
// visuals.values[1] = number of the repeat, 0 = the original
// visuals.values[2] = position in the slice, 0..1
#include "devices/effects/DelayBank.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bitlody::fx {

namespace {

constexpr double kLongestSeconds = 4.0;         // of a slice; longer ones are halved until they fit

class Stutter final : public AudioEffect {
public:
    enum { kInterval, kOffset, kChance, kVariation, kLength, kGrid, kGate, kDecay, kDrop, kHold, kMix, kCount };

private:
    // Where the sound comes from: the input, or a place in the recording.
    struct Head {
        bool live = true;
        double position = 0.0;                  // frame number in the recording
        double speed = 1.0;
        float gain = 1.0f;
    };

    void start() override {
        longest_ = framesFor(1000.0 * kLongestSeconds);
        fade_ = std::max(8, framesFor(2.5));
        std::size_t size = 16;
        while (size < static_cast<std::size_t>(longest_ + 4 * fade_ + 16)) size *= 2;
        for (auto& tape : tape_) tape.assign(size, 0.0f);
        mix_.prepare(rate(), 10.0);
        setTail(kLongestSeconds);
    }

    void clear() noexcept override {
        clock_.reset();
        recorded_ = joined_ = 0;
        now_ = before_ = {};
        fading_ = 0;
        running_ = held_ = false;
        slice_ = source_ = 0;
        open_ = 1.0f;
    }

    void update(bool jump) noexcept override {
        interval_ = kLengthChoice.beats(whole(kInterval));
        offset_ = 0.25 * whole(kOffset);
        length_ = std::min(kLengthChoice.beats(whole(kLength)), interval_);
        gate_ = param(kGate) * 0.01;
        mix_.set(param(kMix) * 0.01f, jump);
    }

    // ------------------------------------------------------------------------------- what to play
    void change(const Head& next) noexcept {
        if (next.live && now_.live) return;
        before_ = now_;
        now_ = next;
        fading_ = fade_;
    }

    // Catches slice number `slice`, which began `elapsed` frames ago, to repeat it.
    void begin(std::int64_t slice, double elapsed, double grid, double perFrame) noexcept {
        source_ = slice;
        startFrame_ = recorded_ - static_cast<std::int64_t>(std::llround(elapsed));
        endFrame_ = startFrame_ + static_cast<std::int64_t>(std::ceil(grid / perFrame));
        captured_ = grid;
        complete_ = startFrame_ >= recorded_ - joined_;
        running_ = true;
    }

    // Plays a slice from `into` on, a part 0..1 of it.
    void enter(std::int64_t slice, double into, double grid, double perFrame) noexcept {
        // The beginning of the slice was not recorded, because the song started or jumped into it: the next one takes its place.
        if (!complete_ && slice != source_) begin(slice, into * grid / perFrame, grid, perFrame);
        slice_ = slice;
        sliceFrames_ = grid / perFrame;
        sliceFrame_ = into * sliceFrames_;
        if (slice == source_) {
            change({});
            return;
        }
        const double n = static_cast<double>(std::max<std::int64_t>(1, slice - source_)), speed = std::exp2(-std::min(36.0, static_cast<double>(param(kDrop)) * n) / 12.0);
        change({false, static_cast<double>(startFrame_) + std::round(sliceFrame_ * speed), speed, static_cast<float>(std::pow(1.0 - 0.01 * static_cast<double>(param(kDecay)), n))});
    }

    void locate(double beat, double perFrame) noexcept {
        double grid = kLengthChoice.beats(whole(kGrid));
        while (grid / perFrame > longest_) grid *= 0.5;
        if (running_) grid = std::min(grid, captured_);             // more was not recorded

        if (on(kHold)) {
            const double at = beat / grid + kTinyPhase, index = std::floor(at), into = at - index;
            if (!running_ || !held_) {
                // Repeats the slice before the moment in which hold was switched on. Without one it plays the first slice once.
                const bool known = (into + 1.0) * grid / perFrame <= static_cast<double>(joined_);
                begin(0, (into + (known ? 1.0 : 0.0)) * grid / perFrame, grid, perFrame);
                held_ = true;
                enter(known ? 1 : 0, into, grid, perFrame);
            } else if (index != index_) {
                enter(slice_ + 1, 0.0, grid, perFrame);             // also after a jump: the slice stays, only its place moves
            }
            index_ = index;
            return;
        }

        const double cycle = std::floor((beat - offset_) / interval_ + kTinyPhase), since = std::max(0.0, beat - offset_ - cycle * interval_);
        const auto place = static_cast<std::int64_t>(cycle);
        const bool wanted = since < length_ - interval_ * kTinyPhase && hashUnit(static_cast<std::uint64_t>(place), static_cast<std::uint64_t>(whole(kVariation))) * 100.0f < param(kChance);
        if (!wanted) {
            if (running_) change({});
            running_ = held_ = false;
            slice_ = source_ = 0;
            return;
        }
        const double at = since / grid + kTinyPhase, slice = std::floor(at);
        if (!running_ || held_ || place != place_ || since < since_ - perFrame) {       // the last one: the song jumped back
            begin(0, since / perFrame, grid, perFrame);
            held_ = false;
            place_ = place;
            slice_ = -1;
        }
        since_ = since;
        if (static_cast<std::int64_t>(slice) != slice_) enter(static_cast<std::int64_t>(slice), at - slice, grid, perFrame);
    }

    // --------------------------------------------------------------------------------------- sound
    void record(float left, float right) noexcept {
        // Once the slice and the crossfade behind it are complete, a long stutter must not overwrite them.
        if (running_ && !now_.live && recorded_ > endFrame_ + 2 * fade_) {
            joined_ = 0;                        // what is recorded next does not join on
            return;
        }
        const std::size_t at = static_cast<std::size_t>(recorded_) & (tape_[0].size() - 1);
        tape_[0][at] = left;
        tape_[1][at] = right;
        ++recorded_;
        joined_ = std::min(joined_ + 1, static_cast<std::int64_t>(tape_[0].size()) - 16);
    }

    float read(const std::vector<float>& tape, double position) const noexcept {
        const std::size_t mask = tape.size() - 1;
        const double whole = std::floor(position);
        const auto i = static_cast<std::size_t>(static_cast<std::int64_t>(whole));
        const float fraction = static_cast<float>(position - whole);
        return fraction == 0.0f ? tape[i & mask] : cubicBetween(tape[(i - 1) & mask], tape[i & mask], tape[(i + 1) & mask], tape[(i + 2) & mask], fraction);
    }

    static float soft(float ramp) noexcept { return ramp * ramp * (3.0f - 2.0f * ramp); }      // without the corners at its ends

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const double start = clock_.advance(info), perFrame = clock_.beatsPerFrame();
        inChunks(info.frames, [&](int) { mix_.tick(); },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    locate(start + i * perFrame, perFrame);
                    record(left[i], right[i]);

                    // The gate closes each slice early, with soft edges.
                    const float slope = 1.0f / static_cast<float>(fade_);
                    const float target = running_ && gate_ < 1.0 ? static_cast<float>(std::clamp((gate_ * sliceFrames_ - sliceFrame_) * static_cast<double>(slope), 0.0, 1.0)) : 1.0f;
                    open_ = std::clamp(target, open_ - slope, open_ + slope);
                    sliceFrame_ += 1.0;

                    const float open = soft(open_), old = soft(static_cast<float>(fading_) * slope), mix = mix_.next();
                    const std::array<float*, 2> io = {left + i, right + i};
                    for (std::size_t c = 0; c < 2; ++c) {
                        const float x = *io[c];
                        float y = now_.live ? x : now_.gain * read(tape_[c], now_.position);
                        if (fading_ > 0) y += old * ((before_.live ? x : before_.gain * read(tape_[c], before_.position)) - y);
                        *io[c] = x + mix * (y * open - x);
                    }
                    now_.position += now_.speed;
                    before_.position += before_.speed;
                    if (fading_ > 0) --fading_;
                }
            });
        show(0, running_ ? 1.0f : 0.0f);
        show(1, running_ ? static_cast<float>(slice_ - source_) : 0.0f);
        show(2, running_ ? static_cast<float>(std::min(1.0, sliceFrame_ / sliceFrames_)) : 0.0f);
    }

    std::array<std::vector<float>, 2> tape_;            // power of two; frame n is at n modulo the size
    std::int64_t recorded_ = 0, joined_ = 0;            // frames written, and how many of the last ones follow each other without a gap
    int longest_ = 0, fade_ = 64;                       // frames
    BeatClock clock_;
    Control mix_;
    double interval_ = 4.0, offset_ = 0.0, length_ = 1.0, gate_ = 1.0;

    bool running_ = false, held_ = false, complete_ = false;       // complete: the slice was recorded from its beginning
    std::int64_t place_ = 0, slice_ = 0, source_ = 0;   // which stutter, the slice of it that is playing, and the one that is repeated
    double since_ = 0.0;                                // beats since the stutter began
    double index_ = 0.0;                                // grid line of the repeat while held
    double captured_ = 0.0;                             // beats in the slice
    std::int64_t startFrame_ = 0, endFrame_ = 0;        // the slice in the recording
    double sliceFrame_ = 0.0, sliceFrames_ = 1.0;
    Head now_, before_;
    int fading_ = 0;
    float open_ = 1.0f;
};

}  // namespace

void addStutter(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kUtility, "stutter", "repeat", "Stutter", "口吃重复",
        "Repeats short slices of the sound in time with the song: glitches, drum rolls and fills without editing. Set how often and how likely it happens, or automate "
        "\"hold\" to place a stutter exactly.");
    using D = Stutter;
    Params p(s, D::kCount);
    p[D::kInterval] = kLengthChoice.param("interval", "Interval", "间隔", "1/1").in("When", "时机").tip("How often a stutter may start.");
    p[D::kOffset] = ParamSpec::whole("offset", "Offset", "偏移", 0, 31, 12, "/16").in("When", "时机").tip("Where in the interval it starts, in sixteenth notes.");
    p[D::kChance] = ParamSpec::percent("chance", "Chance", "概率", 100).in("When", "时机").tip("How likely it happens each time. With 0 % it only stutters while hold is on.");
    p[D::kVariation] = ParamSpec::whole("variation", "Variation", "变体", 1, 32, 1).in("When", "时机").tip("Chooses other places for the same chance. The same number always gives the same result.");
    p[D::kLength] = kLengthChoice.param("length", "Length", "长度", "1/4").in("Repeat", "重复").tip("How long it stutters, at most the interval.");
    p[D::kGrid] = kLengthChoice.param("grid", "Grid", "网格", "1/16").in("Repeat", "重复").tip("Length of the slice that is repeated.");
    p[D::kGate] = ParamSpec::percent("gate", "Gate", "门限", 100, 5, 100).in("Repeat", "重复").tip("How much of each slice sounds.");
    p[D::kDecay] = ParamSpec::percent("decay", "Decay", "衰减", 0).in("Repeat", "重复").tip("Each repeat is this much quieter than the one before.");
    p[D::kDrop] = ParamSpec::linear("drop", "Pitch drop", "音高下降", 0, 12, 0, "st").in("Repeat", "重复").tip("Each repeat is this many semitones lower than the one before.");
    p[D::kHold] = ParamSpec::toggle("hold", "Hold", "保持", false).in("When", "时机").tip("Stutters as long as it is on. Made for automation and pads.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 100).in("Output", "输出").tip("Balance between the original and the stutter.");

    const auto length = [](const char* name) { return kLengthChoice.at(name); };
    addPreset(s, "Bar end fill", "小节尾填充", kUtility, {});
    addPreset(s, "Sometimes", "偶尔", kUtility, {{"interval", length("1/2")}, {"offset", 4}, {"chance", 35}});
    addPreset(s, "Machine gun", "机关枪", kUtility, {{"offset", 8}, {"length", length("1/2")}, {"grid", length("1/32")}, {"gate", 70}});
    addPreset(s, "Falling", "坠落", kUtility, {{"offset", 8}, {"length", length("1/2")}, {"grid", length("1/8")}, {"drop", 3}, {"decay", 15}});
    addPreset(s, "Triplet roll", "三连滚奏", kUtility, {{"grid", length("1/16T")}, {"decay", 12}});
    addPreset(s, "Echoing slice", "切片回声", kUtility, {{"offset", 0}, {"length", length("1/1")}, {"grid", length("1/4")}, {"decay", 45}});
    addPreset(s, "Performance", "现场演奏", kUtility, {{"chance", 0}});
    addDevice<Stutter>(list, std::move(s));
}

}  // namespace bitlody::fx
