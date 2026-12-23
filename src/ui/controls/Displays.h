#pragma once
// Pictures of numbers and sound: curves, waveforms, oscilloscope and spectrum. All of them reuse their
// memory, so drawing a frame allocates nothing.
//
// `face` false leaves the background away, to lay one display over another: a CurveDisplay with the same
// bounds as a SpectrumDisplay shows the response of a filter over the sound, and 0..1 is the same frequency
// for both, see SpectrumDisplay::placeOf().
#include "dsp/Fft.h"
#include "dsp/Realtime.h"
#include "engine/MediaPool.h"
#include "ui/controls/Control.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui {

// A curve from left to right: envelopes, filter responses, LFO shapes. x and y run from 0 to 1, y upwards.
// A new shape grows out of the old one. With nodes it can be edited.
class CurveDisplay : public Control {
public:
    explicit CurveDisplay(UiContext& context, Tint tint = &Theme::accent);

    void setCurve(const std::function<float(float x)>& curve);           // sampled now; call it again when the shape changes
    void setPoints(const std::vector<gfx::Point>& points);               // straight lines between points with ascending x
    void setMarker(std::optional<float> x);                              // a dot on the curve: where the envelope or the LFO is
    float zero = 0.0f;                                                   // y from which the area is filled, 0.5 for signed curves
    bool fills = true, face = true;
    int columns = 4, rows = 2;                                           // of the grid

    // ---- Handles
    struct Node { float x = 0.0f, y = 0.0f; std::string label = {}; Tint tint = &Theme::accent; bool on = true; };
    void setNodes(std::vector<Node> nodes);
    int activeNode() const noexcept { return held_ >= 0 ? held_ : over_; }
    std::function<void(int node)> onNodeBegin, onNodeEnd;
    std::function<void(int node, float x, float y)> onNodeDrag;          // where the pointer wants it, inside 0..1; Shift moves it slowly
    std::function<void(int node, float notches)> onNodeWheel;            // e.g. the Q of a filter
    std::function<void(int node)> onNodeReset;                           // double click
    std::function<void(float x, float y)> onBackground;                  // double click beside all nodes: add one

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

protected:
    std::string describe() const override;

private:
    static constexpr int kSamples = 192;
    float valueAt(float x) const noexcept;
    int nodeAt(float x, float y) const noexcept;
    void take(const std::vector<float>& target);
    Tint tint_;
    std::vector<float> shown_, target_;
    std::vector<gfx::Point> line_;
    std::vector<Node> nodes_;
    std::optional<float> marker_;
    bool placed_ = false, morphing_ = false;
    int over_ = -1, held_ = -1;
    float nodeX_ = 0.0f, nodeY_ = 0.0f, lastX_ = 0.0f, lastY_ = 0.0f;
    Spring glow_{0.0f, 0.1f};
};

// An audio file or a part of it.
class WaveformDisplay : public Control {
public:
    enum class Style { bars, solid };                                    // bars for previews, solid for editing
    explicit WaveformDisplay(UiContext& context, Style style = Style::bars, Tint tint = &Theme::accent);

    void setPeaks(WaveformPeaksPtr peaks);                               // null: not known (yet)
    void setLoading(bool loading);                                       // shows that the peaks are on their way
    void setRange(double startFrame, double endFrame);                   // the part to show, end <= start: all of it
    void setProgress(std::optional<float> position);                     // 0..1 of the visible part; what has been played is coloured
    bool face = true;
    bool normalized = true;                                              // quiet files fill the height, too
    std::function<void(float position)> onSeek;                          // click or drag, 0..1

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { stale_ = true; requestFrame(); }
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    struct Column { float low, high; };
    struct Bars { float step, width; };
    static Bars bars(float scale) noexcept;
    RectF plot() const noexcept { return face ? area().inset(7.0f, 5.0f) : area(); }
    void measure(float scale);
    void seek(float x);
    const Style style_;
    Tint tint_;
    WaveformPeaksPtr peaks_;
    double start_ = 0.0, end_ = 0.0;
    std::optional<float> progress_;
    std::vector<Column> lanes_[2];
    bool stale_ = true, loading_ = false, held_ = false;
    float scale_ = 0.0f;                                                 // the columns were made for
    Progress appear_{0.35f};
};

// The sound as the ear does not hear it: the last few milliseconds, held still by a trigger.
class ScopeDisplay : public Control {
public:
    explicit ScopeDisplay(UiContext& context, const ScopeBuffer* source = nullptr, Tint tint = &Theme::play);
    void setSource(const ScopeBuffer* source);                           // has to live until it is replaced; null: a flat line
    void setLength(int samples);                                         // shown at once, 64..4096
    bool face = true;

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    const ScopeBuffer* source_;
    Tint tint_;
    int length_ = 1024;
    std::vector<float> samples_, shown_;
    std::vector<gfx::Point> line_;
    std::uint64_t written_ = 0;
    float level_ = 0.0f;
};

// Loudness of the frequencies from 20 Hz to 20 kHz.
class SpectrumDisplay : public Control {
public:
    enum class Style { curve, bars };                                    // bars: columns of little lights
    explicit SpectrumDisplay(UiContext& context, const ScopeBuffer* source = nullptr, Style style = Style::curve, Tint tint = &Theme::accent);
    void setSource(const ScopeBuffer* source);
    void setSampleRate(double sampleRate);
    bool face = true, showsScale = false;

    static float placeOf(double hz) noexcept;                            // 0..1 from left to right, the scale that filters use as well
    static double hzAt(float place) noexcept;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { prepare(); }

private:
    struct Band { int from, to; float mix; float tilt; };                // bins; mix: between two bins, for low frequencies; tilt: dB added
    void prepare();
    float decibels(int bin) const noexcept;
    float loudness(const Band& band) const noexcept;                     // in dB
    float bandWidth() const noexcept;
    const ScopeBuffer* source_;
    const Style style_;
    Tint tint_;
    double sampleRate_ = 48000.0;
    dsp::Fft fft_{4096};
    std::vector<float> samples_, bins_, shown_, peaks_;
    std::vector<Band> bands_;
    std::vector<gfx::Point> line_;
    std::uint64_t written_ = 0;
    bool moving_ = false;
};

}  // namespace bitlody::ui
