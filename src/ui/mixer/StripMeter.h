#pragma once
// The level of a track beside its fader, on the same scale: the average as bright lights, the peak above it dimmer,
// a line that waits at the highest peak for a moment, a light for 0 dB, and the highest peak so far as a number.
//
// It belongs beside a StripFader with the same top and height. Peaks fall back in the engine, not here.
#include "core/Types.h"
#include "engine/Engine.h"
#include "ui/controls/Control.h"

#include <array>
#include <functional>
#include <string>

namespace bitlody::ui::mixer {

// The highest peak of a track so far. It is kept apart from the meter, because tracks also clip while they are out of
// view.
struct PeakMemory {
    double highest = kSilenceDb;                 // dB
    bool clipped = false;                        // reached 0 dB; stays until somebody clicks
    void note(const MeterReading& now) noexcept;
    void forget() noexcept { highest = kSilenceDb; }                         // playback starts again: only the number
    void reset() noexcept { *this = {}; }
};

class StripMeter final : public Control {
public:
    StripMeter(UiContext& context, PeakMemory& memory);

    std::function<MeterReading()> source;        // asked once per frame
    std::function<void()> onResetAll;            // Ctrl or Cmd and a click
    std::function<std::string()> owner;          // name of the track, for the hint
    bool isOutput = false;                       // the master: here 0 dB really is the end

    float barWidth = 6.0f, barGap = 2.0f;
    float barsX = 0.0f;                          // where the bars begin
    bool showsPeak = true;                       // the number above

    void reset();                                // the number, the line and the clip light
    float yOf(double db) const noexcept;         // for the marks beside it

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    struct Channel {
        float peak = 0.0f, average = 0.0f;       // places on the scale
        float hold = 0.0f;                       // in dB
        double wait = 0.0;                       // seconds until the line begins to fall
    };
    void drawChannel(Canvas& c, const Channel& channel, float x) const;
    PeakMemory& memory_;
    std::array<Channel, 2> channels_;
    std::string peakText_;                       // made when the highest peak changes
    double textOf_ = kSilenceDb;
    bool wasClipped_ = false;
    Progress flash_{0.24f};                      // the light blinks twice before it stays on
};

}  // namespace bitlody::ui::mixer
