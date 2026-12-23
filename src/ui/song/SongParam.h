#pragma once
// Connects a knob, slider or fader with a parameter of the song: of a mixer strip, a built-in device or a
// plug-in. Undo steps, automation, MIDI learn, moving several tracks together and the context menu work the
// same everywhere because of it.
//
//     volume_ = std::make_unique<Fader>(ui, *mixerParam("volume"));                          // with the spec of the parameter
//     volumeParam_ = std::make_unique<SongParam>(*volume_, track, ParamRef{{}, "volume"});
//     void tick(double dt) override { volumeParam_->update(); }
//
// It fills onBegin, onChange, onEnd and onMenuItems of the control. Either of the two may be deleted first.
#include "api/MidiMapper.h"
#include "ui/controls/Value.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

class SongParam {
public:
    SongParam(ValueControl& control, TrackId track, ParamRef target);
    ~SongParam();
    SongParam(const SongParam&) = delete;
    SongParam& operator=(const SongParam&) = delete;

    void setTarget(TrackId track, ParamRef target);         // another parameter from now on; set the spec of the control first
    const MidiMapper::Target& target() const noexcept { return target_; }

    // Shows what the song, automation and MIDI controllers say. Call it from tick() of the view around the
    // control. Returns false when the parameter does not exist (any more).
    bool update();

    // Strip parameters only: other tracks that move along by the same amount, such as the selected ones.
    // Asked when a gesture begins. Without it, or with Alt held, only this track moves.
    std::function<std::vector<TrackId>()> partners;

    // More items for the context menu, in front of automation and MIDI learn.
    std::function<void(std::vector<MenuItem>&)> onMenuItems;

private:
    void begin();
    void change(double value);
    void end();
    void addMenuItems(std::vector<MenuItem>& items) const;
    std::string label() const;

    juce::Component::SafePointer<ValueControl> control_;
    UiContext& ui_;
    MidiMapper::Target target_;
    double start_ = 0.0;                                    // value when the gesture began
    std::vector<std::pair<TrackId, double>> others_;        // partners with their values at that moment
    bool overrode_ = false;                                 // this gesture has switched automation off
};

}  // namespace bitlody::ui
