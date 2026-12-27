#pragma once
// Draws a recording at any zoom: from the overview of a whole song down to its single samples.
//
// The outer shape shows the peaks, the brighter body inside how loud it is on average. From far away it is made of
// the prepared overview (WaveformPeaks); close up of the samples themselves, once they are there.
#include "dsp/AudioData.h"
#include "engine/MediaPool.h"
#include "ui/View.h"
#include "ui/audioclip/WaveAxis.h"

#include <array>
#include <cstdint>
#include <vector>

namespace bitlody::ui::audioclip {

// Everything about a clip that changes how its recording looks. Places as in ClipTime.h.
struct WaveLook {
    double begin = 0.0, end = 0.0;              // the part that is played; the rest is dimmed
    double fadeIn = 0.0, fadeOut = 0.0;         // seconds of the recording
    float gain = 1.0f, zoom = 1.0f;             // zoom: vertical
    Color inside, outside, over;                // over: what is louder than full scale
};

class WavePicture {
public:
    // Any of them may be null. reversed: drawn from the end of the file to its start.
    void setSource(WaveformPeaksPtr peaks, AudioDataPtr audio, bool reversed);
    void setLoop(double origin, double period, double end);
    bool isEmpty() const noexcept { return !peaks_ && !audio_; }
    int channels() const noexcept { return peaks_ ? peaks_->channels : audio_ ? std::min(2, audio_->numChannels()) : 0; }
    double sampleRate() const noexcept { return audio_ ? audio_->sampleRate : peaks_ ? peaks_->sampleRate : 48000.0; }

    float loudest() const noexcept;             // of the whole recording, 0..1; 0: not known yet

    // One channel into `area`, whose left edge is that of the axis. channel -1: all of them in one.
    void draw(Canvas& c, const WaveAxis& axis, RectF area, int channel, const WaveLook& look);

    static constexpr float kStep = 1.0f;        // width of a column

private:
    struct Column { float low = 0.0f, high = 0.0f, body = 0.0f; };
    struct Lane {
        std::vector<Column> columns;
        std::int64_t first = 0;                 // number of the first column, counted from place 0
        double scale = 0.0;                     // of the axis they were made for
        std::uint64_t source = 0;
    };
    bool isClose(double framesPerColumn) const noexcept { return audio_ && framesPerColumn <= 128.0; }
    void measure(Lane& lane, int channel, std::int64_t first, int count, double scale) const;
    Column fromSamples(int channel, double from, double to) const noexcept;
    Column fromPeaks(int channel, double from, double to) const noexcept;
    void drawColumns(Canvas& c, const WaveAxis& axis, RectF area, int lane, int channel, const WaveLook& look);
    void drawSamples(Canvas& c, const WaveAxis& axis, RectF area, int channel, const WaveLook& look);

    WaveformPeaksPtr peaks_;
    AudioDataPtr audio_;
    bool reversed_ = false;
    double origin_ = 0.0, period_ = 0.0, end_ = 0.0;
    std::uint64_t source_ = 1;                  // another number for every source
    std::array<Lane, 3> lanes_;                 // left, right, both
    std::vector<gfx::Point> line_;
};

}  // namespace bitlody::ui::audioclip
