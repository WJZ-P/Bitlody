#pragma once
// The box at the bottom of the browser: what is selected, its waveform, and the controls for listening. It shows the
// state of the Audition and passes on what the user wants.
#include "ui/browser/Audition.h"
#include "ui/controls/Button.h"
#include "ui/controls/Displays.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/Value.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <string>

namespace bitlody::ui::browser {

class PreviewStrip final : public View {
public:
    static constexpr int kHeight = 94;

    // What the strip is about.
    struct Subject {
        std::string key;                    // empty: nothing is selected
        std::string title, note;            // name, and at the right "0.42 s · 124 BPM" or "C4"
        std::string place;                  // the whole path, for the status bar
        juce::File audio;                   // an audio file has a waveform before it was played
        bool canPlay = false;
        bool isLoop = false;                // has a tempo of its own
        std::string whyNot;                 // shown instead of the waveform when it cannot be played
    };

    PreviewStrip(UiContext& context, Audition& audition);

    void show(Subject subject);
    const Subject& subject() const noexcept { return subject_; }
    void setAuto(bool on) { auto_.setOn(on); }
    void setInTempo(bool on) { tempo_.setOn(on); }

    std::function<void()> onPlay;           // play or stop
    std::function<void(bool on)> onAuto, onInTempo;
    std::function<void(double db)> onVolume;        // when the slider was let go

    std::string hintText() override { return subject_.place.empty() ? subject_.title : subject_.place; }
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;

private:
    RectF box() const noexcept { return {8.0f, 0.0f, area().w - 16.0f, area().h - 8.0f}; }
    bool isMine() const { return !subject_.key.empty() && audition_.key() == bareKey(subject_.key); }

    Audition& audition_;
    Subject subject_;
    WaveformDisplay wave_;
    IconButton play_, tempo_, auto_;
    Slider volume_;
    Spinner wait_;
    WaveformPeaksPtr shown_;
    bool playing_ = false;
    std::optional<bool> chinese_;
};

}  // namespace bitlody::ui::browser
