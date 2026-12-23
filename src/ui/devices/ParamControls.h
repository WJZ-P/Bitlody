#pragma once
// Controls that belong to one parameter of a device: knob, list, switch and a row of choices. All of them do
// what SongParam does for a mixer strip: undo steps, automation, MIDI learn, the context menu. They also mark
// what a pending proposal of an AI would change.
//
// In a panel they stand side by side in cells of the same height, with their names on one line. The plain mouse
// wheel is left to the chain, which scrolls; with Alt it changes the value under the pointer.
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Value.h"
#include "ui/devices/DeviceLink.h"
#include "ui/song/SongParam.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui {

namespace cell {
inline constexpr float kKnobRadius = 14.0f;
inline constexpr float kLabelRoom = 14.0f;              // as in Knob
inline float centre(float height) noexcept { return std::max(kKnobRadius + 0.5f, (height - kLabelRoom) / 2.0f); }        // of the knob in a cell of this height
inline float labelTop(float height) noexcept { return centre(height) + kKnobRadius + 2.0f; }                            // of the line with the name, 12 high
}  // namespace cell

class ParamKnob final : public Knob {
public:
    ParamKnob(DeviceLink& link, Param param, Caption label = {});
    const Param& param() const noexcept { return param_; }

    void tick(double dt) override;
    void drawOver(Canvas& c) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    DeviceLink& link_;
    const Param param_;
    SongParam song_;
    std::uint64_t seen_ = 0;
};

// The same as a slider, without a name.
class ParamSlider final : public Slider {
public:
    ParamSlider(DeviceLink& link, Param param);
    void tick(double dt) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    DeviceLink& link_;
    SongParam song_;
    std::uint64_t seen_ = 0;
};

// What the other controls share: a knob that nobody sees does the work, so that lists and switches behave like knobs.
class ParamProxy {
public:
    ParamProxy(DeviceLink& link, Param param);

    const Param& param() const noexcept { return param_; }
    void set(double value) { knob_.change(value); }                      // one undo step
    void showMenu(View& owner, float x, float y);                        // reset, automation, MIDI learn, ask the AI
    bool update();                                                       // from tick(): true when something may look different
    int shown() const noexcept { return param_.choice(); }
    std::optional<int> proposed() const;
    void drawMarks(Canvas& c, RectF r, float radius) const;              // around a control: learning, automation, a proposal
    Caption tip() const;                                                 // name and help

private:
    DeviceLink& link_;
    const Param param_;
    Knob knob_;
    SongParam song_;
    std::uint64_t seen_ = 0;
    bool learning_ = false;
};

// A control with its name below, for everything that is no knob.
class ParamCell : public View {
public:
    ParamCell(DeviceLink& link, Param param, Caption label);
    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;

protected:
    void attach(Control& control);                                       // the one it is about
    virtual void show() = 0;                                             // the control takes over what the parameter is now
    DeviceLink& link_;
    ParamProxy proxy_;
    Caption label_;

private:
    Control* control_ = nullptr;
};

// One of many, as a list that drops down.
class ParamChoice final : public ParamCell {
public:
    ParamChoice(DeviceLink& link, Param param, Caption label = {});
    Dropdown& dropdown() noexcept { return dropdown_; }
    void resized() override;

private:
    void show() override { dropdown_.setIndex(proxy_.shown()); }
    Dropdown dropdown_;
};

class ParamSwitch final : public ParamCell {
public:
    ParamSwitch(DeviceLink& link, Param param, Caption label = {});
    void resized() override;

private:
    void show() override { switch_.setOn(proxy_.shown() != 0); }
    Switch switch_;
};

// Items for a Segmented control: a word, or a picture that is explained by its tooltip.
Segmented::Item wordSegment(Caption text);
Segmented::Item pictureSegment(std::string icon, Caption tip);

// A few choices side by side, usually as icons. Without a label it takes less height.
class ParamSegments final : public ParamCell {
public:
    // texts: what stands in the segments, in the order of the choices; names of icons begin with '@'. Empty: the names of the choices.
    ParamSegments(DeviceLink& link, Param param, std::vector<Caption> texts = {}, Caption label = {}, bool showsLabel = true);
    Segmented& segments() noexcept { return segments_; }
    void resized() override;
    void draw(Canvas& c) override;

private:
    static std::vector<Segmented::Item> itemsOf(const ParamSpec& spec, const std::vector<Caption>& texts);
    void show() override { segments_.setIndex(proxy_.shown()); }
    Segmented segments_;
    const bool showsLabel_;
};

// A list without a name, for the title of a section.
class ParamTitleChoice final : public View {
public:
    ParamTitleChoice(DeviceLink& link, Param param);
    void resized() override { list_.setBounds(getLocalBounds()); }
    void tick(double dt) override;
    void drawOver(Canvas& c) override;

private:
    ParamProxy proxy_;
    Dropdown list_;
};

// One place for two controls of which only one has an effect, such as a rate in Hz and one in note values.
class EitherCell final : public View {
public:
    EitherCell(UiContext& ui, std::unique_ptr<View> first, std::unique_ptr<View> second, std::function<bool()> showsFirst);
    void resized() override;
    void tick(double dt) override;

private:
    std::unique_ptr<View> first_, second_;
    std::function<bool()> showsFirst_;
    Progress swap_{0.14f};
    bool showing_ = true;
};

// The speed of an LFO that can follow the tempo: a knob in Hz or a list of note values, and beside it the
// little note that changes between them.
class SyncedRate final : public View {
public:
    SyncedRate(DeviceLink& link, Param sync, Param notes, Param free, Caption label = {});
    void resized() override;
    void tick(double dt) override;

private:
    ParamProxy proxy_;
    EitherCell rate_;
    IconButton button_;
};

}  // namespace bitlody::ui
