#pragma once
// One channel of the mixer: name, devices, sends, pan, fader with meter, mute, solo and record, and where its sound
// goes. It shows a track and changes it on its own; for everything that concerns more than one track (selection,
// order, peaks of all) it asks the StripHost, which is the mixer.
#include "core/Model.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Button.h"
#include "ui/controls/TextField.h"
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/SendBank.h"
#include "ui/mixer/StripControls.h"
#include "ui/mixer/StripLayout.h"
#include "ui/mixer/StripMeter.h"
#include "ui/song/SongParam.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

class Strip;

class StripHost {
public:
    virtual ~StripHost() = default;

    // The selected tracks when this is one of them, otherwise just this one: whom an action means.
    virtual std::vector<TrackId> meant(TrackId track) const = 0;
    virtual void pressed(TrackId track) = 0;                                 // some control in it: selects the track unless it is selected
    virtual void clicked(TrackId track, juce::ModifierKeys mods) = 0;        // its name or background
    virtual MeterReading level(TrackId track) = 0;
    virtual void resetAllPeaks() = 0;
    virtual void openDevice(TrackId track, DeviceId device) = 0;             // no device: the chain
    virtual void showMenu(TrackId track, View& owner, float x, float y) = 0;
    virtual void showOutputs(TrackId track, View& owner) = 0;

    enum class Switch { mute, solo, arm };
    virtual void toggle(Switch what, TrackId track, bool on, juce::ModifierKeys mods) = 0;

    // The name is being dragged to another place.
    virtual void headerDragged(Strip& strip, const juce::MouseEvent& e) = 0;
    virtual void headerReleased(Strip& strip, bool commit) = 0;              // false: everything goes back
    // Something is being dragged over the strip, at this place in it. Nothing: it has left again.
    virtual void draggedOver(Strip& strip, std::optional<gfx::Point> at) = 0;
};

// The coloured top of a strip with the name. A double click edits the name right there.
class StripHeader final : public Control, public Cancellable {
public:
    StripHeader(UiContext& context, Strip& strip);

    void rename();
    bool cancelDrag() override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    bool onFold(float x) const noexcept;
    Strip& strip_;
    std::unique_ptr<TextField> editor_;
    std::string name_, shownName_;               // shownName_: cut to the room it has
    float room_ = -1.0f, textWidth_ = 0.0f;
    bool iconFits_ = false, held_ = false, overFold_ = false;
    DragGesture drag_;
    juce::ModifierKeys pressMods_;
};

// Where the sound goes: the master or a group. Opens a menu.
class OutputButton final : public Control {
public:
    explicit OutputButton(UiContext& context) : Control(context) { focusable = false; }
    void show(std::string name, std::optional<int> color);       // of the group; none for the master
    std::function<void()> onPress;               // without it there is no choice, just the name
    void draw(Canvas& c) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    std::string name_, shown_;
    float width_ = -1.0f;
    std::optional<int> color_;
};

// On the master: how many tracks are muted, or soloed. A click ends it for all of them.
class CountPill final : public Control {
public:
    CountPill(UiContext& context, std::string letter, Tint tint) : Control(context), letter_(std::move(letter)), text_(letter_), tint_(tint) { focusable = false; }
    void setCount(int count);
    int count() const noexcept { return count_; }
    std::function<void()> onPress;
    Caption none, some;                          // hints; the number comes in front of `some`
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent&) override { rise(); }
    std::string hintText() override { return count_ > 0 ? std::to_string(count_) + some.in(ui) : none.in(ui); }

private:
    const std::string letter_;
    std::string text_;
    const Tint tint_;
    int count_ = 0;
    Spring lit_{0.0f, 0.10f};
};

class Strip final : public View, public DropTarget {
public:
    Strip(UiContext& context, StripHost& host, std::shared_ptr<const Track> track, PeakMemory& peaks);

    TrackId track() const noexcept { return id_; }
    const Track& song() const noexcept { return *track_; }       // the state it shows
    // As shown. The master has its name from the program, so that it follows the language.
    const std::string& name() const noexcept { return isMaster() ? master_ : track_->name; }

    // The track as it is now. `proposed`: as an AI wants it, null when it changes nothing here.
    void setTrack(std::shared_ptr<const Track> track, const Project& project, const Track* proposed, bool animated);
    void setLayout(const StripLayout& layout);
    const StripLayout& layout() const noexcept { return layout_; }
    void setAudible(bool audible) { audible_ = audible; }        // false: muted, or somebody else has a solo
    void setMembers(int members) { members_ = members; }         // of a folded group
    int members() const noexcept { return members_; }
    void setCounts(int muted, int soloed);                       // of all tracks, for the master
    bool isSelected() const { return ui.editor().isSelected(id_); }
    bool isMaster() const noexcept { return track_->type == TrackType::master; }

    // ---- Motion
    void assemble() { appear_.restart(); requestFrame(); }       // it is new
    void dissolve(float amount) { dissolve_ = amount; }          // it has been deleted; 1: gone
    void setLifted(bool lifted) { lifted_ = lifted; }            // in the hand of the user
    void setRemoved(bool removed) { proposed_.removed = removed; }           // an AI wants to delete it

    void rename() { header_.rename(); }
    void flash() { changed_.trigger(); requestFrame(); }         // undo has changed it
    void refreshStatus(DeviceId device) { slots_.refreshStatus(device); }
    bool isLoading() const { return slots_.isLoading(); }
    RectF deviceArea(DeviceId device) const;
    StripMeter& meter() noexcept { return meter_; }
    StripFader& fader() noexcept { return fader_; }

    // ---- DropTarget: devices, presets and samples
    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override {}                   // the layout decides, not the bounds: they get narrow while a strip folds
    void mouseDown(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    friend class StripHeader;
    void connectMaster();
    void connectTrack();
    void placeParts();
    void drawMarks(Canvas& c) const;
    void drawProposal(Canvas& c) const;
    std::string paramLabel(const char* name, const char* zh) const;      // for the history

    StripHost& host_;
    const TrackId id_;
    std::shared_ptr<const Track> track_;
    StripLayout layout_;
    bool audible_ = true, placed_ = false, dropping_ = false, live_ = false;
    int members_ = 0;
    std::string master_;

    StripHeader header_;
    DeviceSlots slots_;
    SendBank sends_;
    PanSlider pan_;
    StripFader fader_;
    StripMeter meter_;
    LevelField level_;
    TogglePill mute_, solo_, arm_;
    std::unique_ptr<CountPill> muted_, soloed_;          // instead of the first two, for the master
    OutputButton output_;
    SongParam panParam_, faderParam_, levelParam_;

    struct Proposed { std::optional<double> volume, pan; bool mute = false, solo = false, removed = false, any = false; } proposed_;
    Spring dim_{0.0f, 0.10f}, selected_{0.0f, 0.10f}, hover_{0.0f, 0.10f}, drop_{0.0f, 0.10f}, lift_{0.0f, 0.10f};
    Flash changed_{0.5f};
    Progress appear_{0.16f};
    float dissolve_ = 0.0f;
    bool lifted_ = false;
};

// Where a level is on the fader and the meter, in the coordinates of the strip.
float yOfLevel(const StripLayout& layout, double db) noexcept;
// The numbers of that scale, right-aligned.
void drawScaleNumbers(Canvas& c, const Theme& theme, const StripLayout& layout, float right);

}  // namespace bitlody::ui::mixer
