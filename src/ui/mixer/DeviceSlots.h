#pragma once
// The devices of a track as a short list in its strip. A click opens a device, the light in front bypasses it, and
// rows can be dragged to another place or strip. An empty row, or the bar that appears below the last one, opens the
// search for something new. What a compressor takes away is shown as a thin bar in its row.
//
// Rows keep copies of what they show, so nothing here points into a song that may be gone.
#include "devices/Device.h"
#include "engine/Engine.h"
#include "ui/DragGesture.h"
#include "ui/controls/Control.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::mixer {

// What a device does in the chain, also for plug-ins. Unknown ones count as audio effects.
DeviceKind roleOf(UiContext& ui, const Device& device);
// Its name. The name of a type or of a factory preset is shown in the language of the interface.
const std::string& titleOf(const UiContext& ui, const Device& device);

// One line of the list.
class SlotRow final : public Control {
public:
    enum class Kind {
        device,
        empty,                                   // a place for the next one
        more,                                    // "+3": the others have no room
        add                                      // a thin bar, when there is no empty place
    };
    static constexpr float kLightWidth = 16.0f;  // at the left, where a click bypasses
    enum class Change { none, added, removed, changed };                     // what the pending proposal does with it
    SlotRow(UiContext& context, Kind kind);
    void appear() { appear_.restart(); }                                     // it is new: little squares fly together

    void show(const Device& device, Change change);                          // Kind::device
    void setCount(int hidden, bool all);                                     // Kind::more; all: no device is on show
    float brightness = 1.0f;                                                 // Kind::empty: at rest; under the pointer all are bright
    void refreshStatus();                                                    // asks the engine again
    DeviceId device() const noexcept { return device_; }
    Kind kind() const noexcept { return kind_; }
    bool isLoading() const noexcept { return state_ == DeviceState::loading; }
    bool isGhost() const noexcept { return change_ == Change::added; }

    std::function<void()> onPress;                                           // selects the strip
    std::function<void()> onOpen;                                            // a click
    Spring y{0.0f, 0.14f, 0.9f};                                             // where it is; its bounds are where it goes

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    bool onLight(float x) const noexcept { return kind_ == Kind::device && !isGhost() && x < kLightWidth; }
    void drawDevice(Canvas& c, RectF r);
    const Kind kind_;
    DeviceId device_;
    std::string name_, type_, shownName_;        // shownName_: cut to the width it was made for
    float shownWidth_ = -1.0f;
    bool enabled_ = true, overLight_ = false, held_ = false;
    Change change_ = Change::none;
    int hidden_ = 0;
    bool all_ = false;
    DeviceState state_ = DeviceState::ready;
    std::string problem_;
    std::shared_ptr<const DeviceVisuals> visuals_;
    double lookAgain_ = 0.0;                     // when to ask for visuals_ the next time
    float reduction_ = 0.0f;                     // dB
    Spring lit_{1.0f, 0.10f};
    Progress appear_{0.16f};
    DragGesture drag_;
};

class DeviceSlots final : public View {
public:
    static constexpr int kRow = 17, kPitch = 19, kAddBar = 7;
    explicit DeviceSlots(UiContext& context) : View(context) { setInterceptsMouseClicks(false, true); }      // between the rows is the strip

    std::function<void()> onPress;
    std::function<void(DeviceId)> onOpen;

    // The devices of a track and, if there is one, the same track as an AI proposes it. `animated`: rows glide.
    void setTrack(const Track& track, const Track* proposed, bool animated);
    void setRows(int rows);                      // how many have room
    void refreshStatus(DeviceId device);         // empty: of all
    bool isLoading() const;
    RectF rowArea(DeviceId device) const;        // empty when it is not on show

    // ---- Something is being dragged over the strip
    struct Gap { DeviceId before; int index = 0; };
    std::optional<Gap> gapFor(const DragItem& item, float y) const;          // where it would go; nothing: it has no place in the chain
    void showGap(std::optional<Gap> gap);

    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { place(false); }

private:
    void place(bool animated);
    void pickDevice(View& owner);
    void showHidden(View& owner);
    TrackId track_;
    bool playsNotes_ = false;                    // an instrument track: takes instruments and note effects, too
    std::vector<DeviceKind> roles_;              // of all devices
    std::vector<DeviceId> ids_;
    std::vector<std::unique_ptr<SlotRow>> devices_, empty_;
    SlotRow more_{ui, SlotRow::Kind::more}, add_{ui, SlotRow::Kind::add};
    int rows_ = 3;
    std::optional<Gap> gap_;
    Spring gapY_{0.0f, 0.10f}, gapShown_{0.0f, 0.10f};
    bool placed_ = false;
};

}  // namespace bitlody::ui::mixer
