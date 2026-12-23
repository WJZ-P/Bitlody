#pragma once
// What stands between and around the cards of the device chain: the track at the beginning, the level lights
// with their "+" between two devices, the places where something can be added, the output at the end, and what an
// AI proposes to add.
#include "ui/controls/Button.h"
#include "ui/controls/Control.h"
#include "ui/controls/Meter.h"
#include "ui/devices/DeviceLink.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

// A name on a few short lines, one below the other. The lines are worked out again only when something changes,
// because the chain draws them with every frame while the song plays.
class StackedText {
public:
    static constexpr float kLine = 15.0f;
    // Centred at cx, in the small font. Lines that would end below `bottom` are left out. Returns where the last one ends.
    float draw(Canvas& c, const std::string& text, float cx, float top, float width, float bottom, Color color);

private:
    std::string text_;
    float width_ = -1.0f;
    std::vector<std::string> lines_;
};

// The track whose devices are shown. A click lists all tracks, the arrows go to the one above or below.
class SourceTile final : public Control {
public:
    static constexpr int kWidth = 62;
    explicit SourceTile(UiContext& ui);
    void setTrack(TrackId track);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

protected:
    std::string describe() const override;
    void contextMenu(float x, float y) override;

private:
    void step(int by);
    TrackId track_;
    StackedText name_;
    IconButton up_, down_;
    std::uint32_t notes_ = 0;
    Flash note_{0.25f};
};

// The gap in front of a device, or behind the last one. The lights show the level of the device before it, or
// flash with the notes in front of the instrument.
class ChainLink final : public Control {
public:
    static constexpr int kWidth = 24;
    explicit ChainLink(UiContext& ui);

    enum class Signal { notes, audio };
    // from: the device that the sound comes out of, empty for the first link
    void connect(TrackId track, DeviceId from, Signal signal);
    std::function<void()> onAdd;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

protected:
    std::string describe() const override { return ui.tr("Click to add a device here", "点击在这里添加设备"); }

private:
    TrackId track_;
    DeviceId from_;
    Signal signal_ = Signal::audio;
    std::uint32_t notes_ = 0;
    float left_ = 0.0f, right_ = 0.0f;
    Flash note_{0.22f};
};

// An empty place that wants a device.
class AddTile final : public Control {
public:
    AddTile(UiContext& ui, std::string icon, Caption title, Caption text);
    std::function<void()> onAdd;
    void setLarge(bool large) { large_ = large; }           // with words
    int idealWidth() const noexcept { return large_ ? 168 : 46; }
    void setInviting(bool inviting);                        // something that fits is being dragged

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

protected:
    std::string describe() const override { return tooltip; }

private:
    std::string icon_;
    Caption title_, text_;
    StackedText words_;
    bool large_ = false;
    Spring inviting_{0.0f, 0.1f};
};

// What leaves the chain: level of the track.
class OutputTile final : public Control {
public:
    static constexpr int kWidth = 48;
    explicit OutputTile(UiContext& ui);
    void setTrack(TrackId track) { track_ = track; }

    void draw(Canvas& c) override;
    void resized() override;

protected:
    std::string describe() const override { return ui.tr("Level behind the fader of the track", "经过轨道推子之后的电平"); }

private:
    TrackId track_;
    LedMeter meter_;
};

// A device that would be here after accepting the proposal of an AI.
class GhostTile final : public Control {
public:
    static constexpr int kWidth = 190;
    GhostTile(UiContext& ui, Device device);
    DeviceId device() const noexcept { return device_.id; }
    void follow(const Device& device);
    void vanish();
    bool isGone() const noexcept { return leaving_ && there_.value() <= 0.01f; }
    bool isLeaving() const noexcept { return leaving_; }

    void draw(Canvas& c) override;
    void tick(double dt) override;

protected:
    std::string describe() const override { return ui.tr("Proposed by the AI. Accept or reject it in the bar above", "AI 建议添加的设备，在建议条上接受或放弃"); }

private:
    void readValues();
    Device device_;
    std::vector<std::pair<std::string, std::string>> values_;       // name, text: what differs from the defaults
    bool chinese_ = false, leaving_ = false;
    Spring there_{0.0f, 0.16f};
};

}  // namespace bitlody::ui
