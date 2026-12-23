#pragma once
// Pictures that several devices have in common: envelopes, waves, LFOs, the filter of a voice, levels over time.
#include "ui/devices/Picture.h"
#include "ui/devices/Section.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

// Attack, decay, sustain and release with handles. Times are drawn on the scale of their knobs, so that a
// short attack can still be taken hold of beside a long release.
class EnvelopePicture final : public HandlePicture {
public:
    // prefix: "" for "attack", "filter_" for "filter_attack", "op1_"...
    EnvelopePicture(DeviceLink& link, const std::string& prefix = {});
    void setPrefix(const std::string& prefix);              // the same for another envelope of the device
    std::function<float()> level;                           // 0..1, where it is right now, as a faint line

protected:
    void drawPicture(Canvas& c, RectF plot) override;
    void layHandles(std::vector<Handle>& all) override;
    void moveHandle(int handle, float x, float y) override;
    RectF plotArea() const override { return area().inset(7.0f, 8.0f); }

private:
    struct Shape { float attack, decay, release, sustain; };          // x of the ends of the parts, height
    Shape shape() const noexcept;
    Param attack_, decay_, sustain_, release_;
    Line line_;
};

// A few cycles of a wave: y -1..1 for a phase that runs from 0 to `cycles`.
class WavePicture final : public Picture {
public:
    WavePicture(DeviceLink& link, std::function<float(double phase)> wave, double cycles = 2.0);
    std::function<float()> marker;                          // phase 0..1 of a dot on the wave; negative: none
    std::function<bool()> moves;                            // true: the wave itself is changing all the time

protected:
    void drawPicture(Canvas& c, RectF plot) override;
    RectF plotArea() const override { return area().inset(6.0f, 9.0f); }

private:
    std::function<float(double)> wave_;
    double cycles_;
    Line line_;
};

// What comes out of the device: the last few milliseconds, held still by a trigger.
class ScopePicture final : public Picture {
public:
    explicit ScopePicture(DeviceLink& link);
    void tick(double dt) override;

protected:
    void drawPicture(Canvas& c, RectF plot) override;

private:
    static constexpr int kLength = 1024;
    std::vector<float> samples_, shown_;
    Line line_;
    std::uint64_t written_ = 0;
    float level_ = 0.0f;
};

// The response of the filter in a voice, with cutoff and resonance as a handle. Devices "poly" and "sampler".
class VoiceFilterPicture final : public HandlePicture {
public:
    // firstType: number of the "filter_type" that is a low pass; one below it means off. liveCutoff: index into the
    // visuals of the frequency as it is played right now, -1: not told.
    VoiceFilterPicture(DeviceLink& link, int firstType, int liveCutoff);

protected:
    void drawPicture(Canvas& c, RectF plot) override;
    void layHandles(std::vector<Handle>& all) override;
    void moveHandle(int handle, float x, float y) override;
    RectF plotArea() const override { return area().inset(1.0f, 2.0f); }

private:
    bool isOff() const noexcept { return type_.choice() < firstType_; }
    const int firstType_, liveCutoff_;
    const Param type_, slope_, cutoff_, resonance_, envelope_;
    Line line_;
    Spring live_{0.0f, 0.08f};
};

// In dB, for a filter of analog/VoiceFilter.h. type: low, band, high, notch, ladder; resonance 0..1.
float voiceFilterDb(int type, bool steep, double cutoff, double resonance, double hz, double sampleRate) noexcept;

// What a level did during the last seconds: one value for every frame that was drawn.
class History {
public:
    explicit History(std::size_t length = 240) : values_(length, 0.0f) {}
    void push(float value) noexcept {
        values_[at_] = value;
        at_ = (at_ + 1) % values_.size();
    }
    std::size_t size() const noexcept { return values_.size(); }
    float operator[](std::size_t i) const noexcept { return values_[(at_ + i) % values_.size()]; }     // 0: the oldest
    float newest() const noexcept { return values_[(at_ + values_.size() - 1) % values_.size()]; }
    void fill(float value) { std::fill(values_.begin(), values_.end(), value); }

private:
    std::vector<float> values_;
    std::size_t at_ = 0;
};

// The shape of an LFO of the effects (EffectCurves.h), left and right channel, with a light where it is.
class LfoWavePicture final : public Picture {
public:
    // phase: between the channels, may not exist; depth: draws it dim at 0; now: -1..1
    LfoWavePicture(DeviceLink& link, Param shape, Param phase, Param depth, std::function<float()> now);

protected:
    void drawPicture(Canvas& c, RectF plot) override;

private:
    const Param shape_, phase_, depth_;
    const std::function<float()> now_;
    Line left_, right_;
};

// The speed of an LFO that is either a note length or, when that is "free", a frequency.
void addRate(DeviceLink& link, Section& section, const std::string& sync, const std::string& rate);

// Two pictures side by side, the left one square or a part of the width.
class PicturePair final : public View {
public:
    PicturePair(UiContext& ui, std::unique_ptr<View> left, std::unique_ptr<View> right, float leftPart = 0.0f);        // leftPart 0: square
    void resized() override;

private:
    std::unique_ptr<View> left_, right_;
    const float leftPart_;
};

// What a dynamics processor did during the last seconds: the level as a hill from below, how far it was turned
// down as an area from above, and the threshold as a line to drag.
class LevelPicture final : public HandlePicture {
public:
    struct Look {
        float bottom = -60.0f, top = 0.0f;                  // dB
        std::function<float()> level, second;               // dB; second: another level, drawn over the first
        std::function<float()> reduction;                   // dB, >= 0
        std::function<bool()> open;                         // while this is false the level is drawn dim
    };
    LevelPicture(DeviceLink& link, Look look);
    void line(Param param) { line_ = param; }               // at the level of this parameter
    void lineBelow(Param distance) { below_ = distance; }   // so many dB below the first line

    void tick(double dt) override;

protected:
    void drawPicture(Canvas& c, RectF plot) override;
    void layHandles(std::vector<Handle>& all) override;
    void moveHandle(int handle, float x, float y) override;
    RectF plotArea() const override { return area().inset(1.0f, 2.0f); }

private:
    float place(double db) const noexcept { return static_cast<float>((db - look_.bottom) / (look_.top - look_.bottom)); }
    float db(float place) const noexcept { return look_.bottom + place * (look_.top - look_.bottom); }
    void curve(Line& line, RectF plot, const History& values, const std::function<float(float)>& y) const;
    const Look look_;
    Param line_, below_;
    History levels_, seconds_, reductions_, opens_;
    float level_ = -100.0f, second_ = -100.0f, reduction_ = 0.0f, open_ = 0.0f;       // most since the last entry
    double waited_ = 0.0;
    int quiet_ = 1 << 20;                                   // entries since the last sound
    float lastLevel_ = -100.0f, lastSecond_ = -100.0f;
    Line drawn_, part_;
};

// "1.20 k", "800": frequencies for the scales of pictures.
std::string shortHz(double hz);
inline float gainToDb(float gain) noexcept { return gain <= 1.0e-5f ? -100.0f : 20.0f * std::log10(gain); }

// The lines at 100 Hz, 1 kHz and 10 kHz, with their names at the lower edge.
void drawHzGrid(Canvas& c, const Theme& theme, RectF plot, bool named);

}  // namespace bitlody::ui
