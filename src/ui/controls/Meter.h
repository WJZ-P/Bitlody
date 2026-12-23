#pragma once
// Level meter made of little lights, with peak hold and a clip mark.
//
//     auto meter = std::make_unique<LedMeter>(ui);
//     meter->source = [this] { const auto m = ui.engine().meter(track); return LedMeter::Levels{m.peakL, m.peakR}; };
//
// The source is asked once per frame. The meter keeps frames coming while something in it still moves, but
// nothing is asked while no frames are made: whoever knows that sound is coming (the main view) wakes it.
#include "ui/controls/Control.h"

#include <array>
#include <functional>
#include <string>

namespace bitlody::ui {

class LedMeter : public Control {
public:
    struct Levels { float left = 0.0f, right = 0.0f; };          // peaks as gain, 1 = 0 dB
    enum class Kind {
        level,
        reduction                                                // how much a compressor takes away: a gain below 1, shown from the top down to -24 dB
    };
    explicit LedMeter(UiContext& context, int channels = 2, bool vertical = true, Kind kind = Kind::level);

    std::function<Levels()> source;
    void setLevels(float left, float right);                     // instead of a source
    bool showsClip = false;                                      // a light at the end that stays on after 0 dB was exceeded; a click turns it off
    bool isClipped() const noexcept { return clipped_; }
    void resetClip();

    static float place(float gain) noexcept;                     // 0..1 along the meter; the scale of the lights
    float yOf(float db) const noexcept;                          // of a vertical meter, for the marks beside it

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;

protected:
    std::string describe() const override;

private:
    struct Channel { float level = 0.0f, peak = 0.0f, hold = 0.0f; };      // places along the meter, seconds
    void take(Channel& channel, float gain) noexcept;
    RectF scaleArea() const noexcept;
    void drawChannel(Canvas& c, const Channel& channel, RectF r) const;
    const int channels_;
    const bool vertical_;
    const Kind kind_;
    std::array<Channel, 2> state_;
    std::array<float, 2> incoming_{};
    bool clipped_ = false;
};

}  // namespace bitlody::ui
