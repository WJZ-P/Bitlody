#pragma once
// What one wants to know about the whole mix, next to the master fader: the spectrum, how loud it is now and has been
// since playback started, and how much room there is up to 0 dB. A button measures the whole song without playing it.
#include "dsp/Realtime.h"
#include "engine/Engine.h"
#include "ui/controls/Button.h"
#include "ui/controls/Displays.h"
#include "ui/controls/Indicators.h"
#include "ui/mixer/Loudness.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::mixer {

class MasterInfo final : public View {
public:
    static constexpr int kWidth = 138;
    explicit MasterInfo(UiContext& context);

    std::function<MeterReading()> level;         // of the master
    std::function<double()> peak;                // its highest peak so far, in dB
    std::function<void()> onReset;               // a click on the numbers: peaks and loudness start again
    void setScope(const ScopeBuffer* scope);     // where the sound comes from; the engine's by default

    void restart() noexcept { loudness_.reset(); requestFrame(); }           // playback starts, or the user wants to measure anew
    const LiveLoudness& loudness() const noexcept { return loudness_; }

    void tick(double dt) override;
    void resized() override;

private:
    // The box with the numbers. A click resets them.
    class Card final : public Control {
    public:
        explicit Card(MasterInfo& info) : Control(info.ui), info_(info) { focusable = false; }
        void draw(Canvas& c) override;
        void mouseDown(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent&) override { rise(); }
        std::string hintText() override;
    private:
        MasterInfo& info_;
    };

    void listen(double dt);
    void measureSong();
    void showMeasured(double lufs, double truePeak);
    void drawBar(Canvas& c, RectF r) const;

    const ScopeBuffer* scope_ = nullptr;
    std::uint64_t heard_ = 0;                    // samples of the scope that have been counted
    std::vector<float> samples_;
    LiveLoudness loudness_;
    double monoPower_ = 0.0;                     // of the scope, as slow as the average of the meter
    double silence_ = 10.0;                      // seconds since the last sound
    std::string now_, whole_, room_ = "--";      // the numbers as text, made when they change
    double shownNow_ = kSilenceDb, shownWhole_ = kSilenceDb, shownPeak_ = kSilenceDb;
    Spring bar_{0.0f, 0.25f};

    SpectrumDisplay spectrum_;
    Card card_;
    Button measure_;
    Spinner spinner_;
    std::string measured_;                       // of the whole song: "-14.2 LUFS"
    std::uint64_t measuredRevision_ = 0;         // the song has changed since: the result is old
    bool measuring_ = false;
    std::optional<bool> chinese_;
};

}  // namespace bitlody::ui::mixer
