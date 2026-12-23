#pragma once
// The settings of an audio clip, to the right of its waveform: gain and fades, pitch, the way it follows the tempo of
// the song, slices, and how loud it is. Every control changes the song through AudioModel.
#include "ui/View.h"
#include "ui/audioclip/AudioModel.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Value.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::audioclip {

class AudioInspector final : public View {
public:
    static constexpr int kWidth = 252, kHeight = 336;           // the height is what it needs

    AudioInspector(UiContext& context, AudioModel& model);

    std::function<void()> onSliceToClips, onSliceToSampler;

    void refresh();                                             // shows what the song says; once per frame
    std::vector<MenuItem> normaliseMenu();

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override { return {}; }

private:
    struct Label { Caption text; RectF area; Align align = Align::left; bool title = false; };
    void bind(ValueControl& control, const char* en, const char* zh, std::function<void(edit::ClipChanges&, double)> set);
    void setFade(bool in, double ms);
    double fadeMs(bool in) const;
    void setBpm(double bpm);
    void setMode(StretchMode mode);
    void turnToPeak(double db);
    void turnToLoudness(double lufs);
    void changeGain(double by, const std::string& label);
    void drawLoudness(Canvas& c);

    AudioModel& model_;
    Knob gain_, pitch_, fine_;
    NumberField fadeIn_, fadeOut_, bpm_;
    Segmented mode_;
    Button half_, twice_, detect_, reverse_, normalise_;
    Switch slices_;
    Dropdown by_;
    Slider sensitivity_;
    Button toClips_, toSampler_;
    std::vector<Label> labels_;
    RectF loudness_;
    std::vector<float> lines_;                                  // separators, their y
    double whole_ = 0.0;                                        // semitones that the first of the two pitch knobs shows
    double longest_ = 0.0, tipFor_ = -1.0;                      // of a fade in ms; BPM in the tooltip of detect_
    Spring slicesOn_{0.0f, 0.12f}, measured_{0.0f, 0.2f};
};

}  // namespace bitlody::ui::audioclip
