// "delay": echoes for the left and right channel, side by side or bouncing between the speakers, with
// filters, saturation and modulation in the loop.
//
// Signal flow: input + feedback -> low cut -> high cut -> saturation -> delay line -> echo. The colour is
// in front of the line, so the first echo has it too. The saturation needs CleanCurve::kLatency frames,
// by which the lines are read earlier; an echo therefore arrives exactly after the time that is set.
//
// visuals.values[0] and [1] = time of the left and right echo now, ms
// visuals.values[2] = gain of the ducking now, linear
// visuals.values[3] = level of the echoes, linear
#include "devices/effects/CutFilter.h"
#include "devices/effects/DelayBank.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Oversampler.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

constexpr double kLongestSeconds = 10.0;        // longer times are halved until they fit
constexpr double kMaxSwingMs = 4.0;
constexpr int kLoop = CleanCurve::kLatency;     // frames that the signal spends in front of the lines
constexpr double kNearest = kLoop + kChunk + 4; // echoes are read a whole chunk before it is written

class Delay final : public AudioEffect {
public:
    enum { kMode, kSyncLeft, kLeft, kSyncRight, kRight, kLink, kFeedback, kChange, kLowCut, kHighCut, kSaturation, kModRate, kModDepth, kFreeze, kDuck, kDuckRelease, kWidth, kMix, kCount };

private:
    void start() override {
        longest_ = framesFor(1000.0 * kLongestSeconds);
        lines_.resize(2, longest_ + framesFor(kMaxSwingMs) + 8);
        for (Control* c : {&feedback_, &excess_, &open_, &cross_, &drive_, &amount_, &swing_, &duck_, &width_, &dry_, &wet_}) c->prepare(rate(), 15.0);
        for (auto& s : sway_) s.prepare(rate(), 5.0);
        lowCut_.prepare(rate());
        highCut_.prepare(rate());
        fadeStep_ = static_cast<float>(1.0 / (0.04 * rate()));
        inertia_ = 1.0 / (0.015 * rate());
        pull_ = 1.0 / (0.08 * rate());
        attack_ = coefficient(3.0);
    }

    void clear() noexcept override {
        lines_.clear();
        lowCut_.reset();
        highCut_.reset();
        for (auto& c : curves_) c.reset();
        for (auto& c : clean_) c.reset();
        lfo_.reset();
        level_ = 0.0f;
        placed_ = saturating_ = false;
        show(2, 1.0f);
    }

    void update(bool jump) noexcept override {
        // Frozen, the loop passes the echoes on exactly as they are.
        const bool frozen = on(kFreeze);
        const float feedback = param(kFeedback) * 0.01f, saturation = param(kSaturation) * 0.01f;
        feedback_.set(frozen ? 1.0f : feedback, jump);
        excess_.set(frozen ? 0.0f : std::clamp((feedback - 1.0f) * 20.0f, 0.0f, 1.0f), jump);
        open_.set(frozen ? 0.0f : 1.0f, jump);
        lowCut_.set(frozen ? 20.0f : param(kLowCut), jump);
        highCut_.set(frozen ? 20000.0f : param(kHighCut), jump);
        drive_.set(1.0f + 3.0f * saturation, jump);
        amount_.set(frozen ? 0.0f : std::min(1.0f, 4.0f * saturation), jump);
        const double swing = std::min(kMaxSwingMs, 1000.0 * 0.012 / (2.0 * std::numbers::pi * param(kModRate)));      // at most 20 cents
        swing_.set(frozen ? 0.0f : static_cast<float>(param(kModDepth) * 0.01 * swing * 0.001 * rate()), jump);
        cross_.set(whole(kMode) == 1 ? 1.0f : 0.0f, jump);
        const float duck = param(kDuck) * 0.01f;
        duck_.set(40.0f * duck * duck, jump);
        release_ = coefficient(param(kDuckRelease));
        width_.set(param(kWidth) * 0.01f, jump);
        dry_.set(dryOf(param(kMix) * 0.01f), jump);
        wet_.set(wetOf(param(kMix) * 0.01f), jump);
        repeats_ = frozen || feedback >= 0.999f ? 1.0e9 : feedback > 0.001f ? -3.0 / std::log10(static_cast<double>(feedback)) : 1.0;     // until -60 dB
    }

    // Whole frames, so that an echo is an exact copy.
    double framesOf(int sync, int milliseconds, double bpm) const noexcept {
        const double beats = kFreeLengthChoice.beats(whole(sync));
        double frames = beats > 0.0 ? beats * 60.0 / bpm * rate() : param(milliseconds) * 0.001 * rate();
        while (frames > longest_) frames *= 0.5;
        return std::max(std::round(frames), kNearest);
    }

    struct Head {
        double place = 0.0, target = 0.0;       // frames behind the input
        double speed = 0.0;                     // of the head on the tape, frames per frame
        double before = 0.0;                    // where it was, while it crossfades
        float fade = 1.0f;                      // 0 = before .. 1 = place
    };

    void tick(const ProcessInfo& info, int frame) noexcept {
        for (Control* c : {&feedback_, &excess_, &open_, &cross_, &drive_, &amount_, &swing_, &duck_, &width_, &dry_, &wet_}) c->tick();
        lowCut_.tick();
        highCut_.tick();
        const double left = framesOf(kSyncLeft, kLeft, info.bpm), right = on(kLink) ? left : framesOf(kSyncRight, kRight, info.bpm);
        const bool crossfade = whole(kChange) == 1;
        for (std::size_t c = 0; c < 2; ++c) {
            Head& h = heads_[c];
            const double wanted = c == 0 ? left : right;
            if (!placed_) h = {wanted, wanted, 0.0, wanted, 1.0f};
            if (!crossfade) {
                h.target = wanted;
            } else if (h.fade >= 1.0f && h.place != wanted) {
                h.before = h.place;
                h.place = h.target = wanted;
                h.speed = 0.0;
                h.fade = 0.0f;
            }
            const float swing = std::min(swing_.goal(), static_cast<float>(0.5 * (h.place - kNearest)));       // short echoes have less room to move
            sway_[c].set(swing * lfoAt(LfoShape::sine, lfo_.at(frame) + 0.25 * static_cast<double>(c)), !placed_);
            sway_[c].tick();
        }
        placed_ = true;
        const bool saturating = amount_.value() > 0.0f || amount_.goal() > 0.0f;
        if (saturating && !saturating_)
            for (auto& c : curves_) c.reset();          // what it remembers is old
        saturating_ = saturating;
        // A longer time may be chosen at any moment, so a silence of kLongestSeconds is never taken as the end.
        setTail(std::max(kLongestSeconds, repeats_ * std::max(left, right) / rate()));
    }

    // The next frame of an echo, `ahead` frames after the ones that are in the line already.
    float listen(std::size_t c, int ahead) noexcept {
        Head& h = heads_[c];
        if (h.place != h.target) {
            // Like a tape machine that changes its speed: at most an octave up or down, and never abruptly.
            const double gap = h.target - h.place;
            h.speed += (std::clamp(gap * pull_, -1.0, 0.5) - h.speed) * inertia_;
            h.place += h.speed;
            if (std::abs(h.target - h.place) < 2.0e-4 && std::abs(h.speed) < 2.0e-4) {
                h.place = h.target;
                h.speed = 0.0;
            }
        }
        const double shift = static_cast<double>(sway_[c].next()) - kLoop - ahead;
        const auto read = [&](double place) { return lines_.cubic(static_cast<int>(c), std::max(place + shift, 2.0)); };
        float y = read(h.place);
        if (h.fade < 1.0f) {
            h.fade = std::min(1.0f, h.fade + fadeStep_);
            const float old = read(h.before), w = h.fade * h.fade * (3.0f - 2.0f * h.fade);
            y = old + w * (y - old);
        }
        return y;
    }

    void run(float* left, float* right, int count) noexcept {
        using Part = std::array<float, kChunk>;
        std::array<Part, 2> echo, colour, written;
        for (std::size_t c = 0; c < 2; ++c)
            for (int i = 0; i < count; ++i) echo[c][static_cast<std::size_t>(i)] = listen(c, i);

        for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
            const float feedback = feedback_.next(), excess = excess_.next(), open = open_.next(), cross = cross_.next();
            // Bouncing: the left line gets the input in mono and the echoes of the right one, and vice versa.
            const float inL = left[i] + cross * (0.5f * (left[i] + right[i]) - left[i]), inR = right[i] * (1.0f - cross);
            const float backL = feedback * (echo[0][i] + cross * (echo[1][i] - echo[0][i])), backR = feedback * (echo[1][i] + cross * (echo[0][i] - echo[1][i]));
            // Above 100 % the echoes would grow for ever.
            colour[0][i] = open * inL + backL + excess * (bounded(backL) - backL);
            colour[1][i] = open * inR + backR + excess * (bounded(backR) - backR);
            lowCut_.process(colour[0][i], colour[1][i]);
            highCut_.process(colour[0][i], colour[1][i]);
        }
        for (std::size_t c = 0; c < 2; ++c) {
            clean_[c].process(colour[c].data(), count, written[c].data());
            if (!saturating_) continue;
            const float drive = drive_.value(), amount = amount_.value(), driveStep = drive_.step() * 0.25f, amountStep = amount_.step() * 0.25f;
            Part change;
            curves_[c].process(colour[c].data(), count, change.data(), [=](float x, int k) {
                const float t = static_cast<float>(k), gain = drive + driveStep * t;
                return x + (amount + amountStep * t) * (detail::rationalTanh(x * gain) / gain - x);
            });
            for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) written[c][i] += change[i];
        }

        for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
            lines_.write(0, written[0][i]);
            lines_.write(1, written[1][i]);
            lines_.advance();
            drive_.next();
            amount_.next();

            const float loudness = std::max(std::abs(left[i]), std::abs(right[i]));
            level_ += (loudness - level_) * (loudness > level_ ? attack_ : release_);
            ducking_ = 1.0f / (1.0f + duck_.next() * level_);
            const float mid = 0.5f * (echo[0][i] + echo[1][i]), side = 0.5f * (echo[0][i] - echo[1][i]) * width_.next();
            const float dry = dry_.next(), wet = wet_.next() * ducking_, wetL = wet * (mid + side), wetR = wet * (mid - side);
            left[i] = dry * left[i] + wetL;
            right[i] = dry * right[i] + wetR;
            loudest_ = std::max({loudest_, std::abs(wetL), std::abs(wetR)});
        }
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        lfo_.advance(info, 0.0, 0.0, param(kModRate));
        loudest_ = 0.0f;
        inChunks(info.frames, [&](int frame) { tick(info, frame); }, [&](int from, int count) { run(left + from, right + from, count); });
        for (std::size_t c = 0; c < 2; ++c) show(c, static_cast<float>(heads_[c].place * 1000.0 / rate()));
        show(2, ducking_);
        show(3, loudest_);
    }

    DelayBank lines_;
    std::array<Head, 2> heads_;
    std::array<Control, 2> sway_;               // modulation of the places, frames
    CutFilter<Cut::lows, 1> lowCut_;
    CutFilter<Cut::highs, 1> highCut_;
    std::array<CleanCurve, 2> curves_;
    std::array<FixedDelay<kLoop>, 2> clean_;
    Control feedback_, excess_, open_, cross_, drive_, amount_, swing_, duck_, width_, dry_, wet_;
    LfoPhase lfo_;
    int longest_ = 0;
    double inertia_ = 0.0, pull_ = 0.0, repeats_ = 1.0;
    float fadeStep_ = 0.0f, attack_ = 1.0f, release_ = 1.0f, level_ = 0.0f, ducking_ = 1.0f, loudest_ = 0.0f;
    bool placed_ = false, saturating_ = false;
};

}  // namespace

void addDelay(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDelayAndReverb, "delay", "timer", "Delay", "延迟",
        "Echoes in time with the song or in milliseconds, side by side or bouncing from left to right. Use it for space on vocals and leads, for rhythmic patterns and "
        "for dub effects. Ducking keeps the echoes out of the way while something plays.");
    using D = Delay;
    Params p(s, D::kCount);
    p[D::kMode] = ParamSpec::choice("mode", "Mode", "模式", {"stereo", "ping-pong"}, 0, {"立体声", "乒乓"}).in("Time", "时间").tip("Stereo keeps the sides apart; ping-pong bounces between them, starting on the left.");
    p[D::kSyncLeft] = kFreeLengthChoice.param("sync_left", "Left", "左", "1/8D").in("Time", "时间").tip("Time of the left echo as a note length: T is a triplet, D dotted. Free uses the milliseconds.");
    p[D::kLeft] = ParamSpec::time("left", "Left ms", "左毫秒", 2, 5000, 350).in("Time", "时间").tip("Time of the left echo when it is not synced.");
    p[D::kSyncRight] = kFreeLengthChoice.param("sync_right", "Right", "右", "1/4").in("Time", "时间").tip("Time of the right echo as a note length. Free uses the milliseconds.");
    p[D::kRight] = ParamSpec::time("right", "Right ms", "右毫秒", 2, 5000, 500).in("Time", "时间").tip("Time of the right echo when it is not synced.");
    p[D::kLink] = ParamSpec::toggle("link", "Link", "联动", false).in("Time", "时间").tip("The right side uses the time of the left one.");
    p[D::kFeedback] = ParamSpec::percent("feedback", "Feedback", "反馈", 35, 0, 110).in("Loop", "回路").tip("Level of each echo compared to the one before. 100 % and more never fade.");
    p[D::kChange] = ParamSpec::choice("change", "Time change", "时间变化", {"tape", "fade"}, 0, {"磁带", "淡变"}).in("Time", "时间").tip("What happens when the time changes: tape bends the pitch, fade blends over.");
    p[D::kLowCut] = ParamSpec::freq("low_cut", "Low cut", "低切", 20, 2000, 120).in("Loop", "回路").tip("Each echo loses more of the lows. 20 Hz is off.");
    p[D::kHighCut] = ParamSpec::freq("high_cut", "High cut", "高切", 500, 20000, 7000).in("Loop", "回路").tip("Each echo gets darker. 20 kHz is off.");
    p[D::kSaturation] = ParamSpec::percent("saturation", "Saturation", "饱和", 0).in("Loop", "回路").tip("Rounds off loud echoes like a tape.");
    p[D::kModRate] = ParamSpec::freq("mod_rate", "Mod rate", "调制速率", 0.05, 10, 0.5).in("Motion", "运动").tip("Speed at which the echoes drift in pitch.");
    p[D::kModDepth] = ParamSpec::percent("mod_depth", "Mod depth", "调制深度", 0).in("Motion", "运动").tip("How far they drift: from a slight chorus to a worn tape.");
    p[D::kFreeze] = ParamSpec::toggle("freeze", "Freeze", "冻结", false).in("Loop", "回路").tip("Repeats what is in the loop for ever and lets nothing new in.");
    p[D::kDuck] = ParamSpec::percent("duck", "Duck", "闪避", 0).in("Output", "输出").tip("Turns the echoes down while the input is loud.");
    p[D::kDuckRelease] = ParamSpec::time("duck_release", "Duck release", "闪避释放", 20, 2000, 250).in("Output", "输出").tip("How quickly the echoes come back.");
    p[D::kWidth] = ParamSpec::percent("width", "Width", "宽度", 100).in("Output", "输出").tip("0 % puts the echoes in the middle.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 25).in("Output", "输出").tip("Up to 50 % echoes are added to the full original, above that the original fades out.");

    const auto time = [](const char* name) { return kFreeLengthChoice.at(name); };
    addPreset(s, "Dotted eighths", "附点八分", kDelayAndReverb, {});
    addPreset(s, "Ping-pong", "乒乓", kDelayAndReverb, {{"mode", 1}, {"sync_left", time("1/8")}, {"link", 1}, {"feedback", 55}, {"mix", 28}});
    addPreset(s, "Slapback", "短促回声", kDelayAndReverb, {{"sync_left", 0}, {"left", 105}, {"link", 1}, {"feedback", 8}, {"high_cut", 5000}, {"saturation", 25}, {"mix", 24}});
    addPreset(s, "Quarter notes", "四分音符", kDelayAndReverb, {{"sync_left", time("1/4")}, {"link", 1}, {"feedback", 40}});
    addPreset(s, "Triplet bounce", "三连弹跳", kDelayAndReverb, {{"mode", 1}, {"sync_left", time("1/8T")}, {"link", 1}, {"feedback", 60}, {"mix", 26}});
    addPreset(s, "Dub", "Dub 回响", kDelayAndReverb, {{"sync_left", time("1/4D")}, {"link", 1}, {"feedback", 78}, {"low_cut", 250}, {"high_cut", 2600}, {"saturation", 60}, {"mod_depth", 25}, {"mix", 32}});
    addPreset(s, "Worn tape", "旧磁带", kDelayAndReverb, {{"sync_left", 0}, {"left", 420}, {"sync_right", 0}, {"right", 435}, {"feedback", 45}, {"high_cut", 3800}, {"saturation", 45}, {"mod_rate", 0.8}, {"mod_depth", 70}});
    addPreset(s, "Behind the vocal", "人声后方", kDelayAndReverb, {{"sync_left", time("1/4")}, {"sync_right", time("1/8D")}, {"feedback", 38}, {"low_cut", 300}, {"high_cut", 5000}, {"duck", 60}, {"mix", 30}});
    addPreset(s, "Wide doubling", "宽阔叠音", kDelayAndReverb, {{"sync_left", 0}, {"left", 13}, {"sync_right", 0}, {"right", 22}, {"feedback", 0}, {"low_cut", 200}, {"high_cut", 12000}, {"mod_depth", 30}, {"mix", 38}});
    addPreset(s, "Floating", "漂浮", kDelayAndReverb, {{"sync_left", time("1/2")}, {"sync_right", time("1/4D")}, {"feedback", 72}, {"low_cut", 180}, {"high_cut", 4500}, {"mod_rate", 0.2}, {"mod_depth", 50}, {"mix", 35}});
    addDevice<Delay>(list, std::move(s));
}

}  // namespace bitlody::fx
