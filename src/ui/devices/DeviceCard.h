#pragma once
// One device of the chain: a title with its light, name and preset, and the panel of the device below it. The
// title is where the card is taken hold of; the chain around it decides what happens then.
#include "engine/Engine.h"
#include "ui/controls/Button.h"
#include "ui/devices/ChainTiles.h"
#include "ui/devices/DeviceActions.h"
#include "ui/devices/DeviceBody.h"
#include "ui/devices/DeviceLink.h"
#include "ui/devices/PresetBox.h"

#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

class DeviceCard;

// What the chain does for its cards.
class CardOwner {
public:
    virtual ~CardOwner() = default;
    virtual bool isSelected(DeviceId device) const = 0;
    virtual void press(DeviceCard& card, juce::ModifierKeys mods) = 0;           // mouse button down on the title: selects it
    virtual void release(DeviceCard& card, juce::ModifierKeys mods) = 0;         // let go without a drag
    virtual devices::Ids actingOn(DeviceId device) const = 0;                    // the selection when the device is part of it, otherwise just the device
    virtual void setFolded(const devices::Ids& devices, bool folded) = 0;
    virtual void openPluginWindow(DeviceId device) = 0;
    virtual bool isPluginWindowOpen(DeviceId device) const = 0;
    virtual devices::Comparisons& comparisons() = 0;
    virtual std::vector<MenuItem> menuFor(DeviceId device) = 0;
    virtual bool hasKeyboard() const = 0;                                         // the panel is the one that keys go to
    virtual void dragged(juce::ModifierKeys mods) = 0;                            // Alt makes a copy of what is being dragged
};

class DeviceCard final : public View {
public:
    static constexpr int kHeader = 30, kFoldedWidth = 66, kPad = 7;

    DeviceCard(UiContext& context, CardOwner& owner, TrackId track, Cow<Device> device, bool folded);
    ~DeviceCard() override;

    DeviceId device() const noexcept { return link_.id; }
    const Device& model() const noexcept { return link_.device(); }
    DeviceLink& link() noexcept { return link_; }
    void follow(const Cow<Device>& device);                 // the state of the device in the song now
    void setTint(Tint tint);
    void statusChanged();                                   // the engine has news about it

    // ---- Size. The width moves while the card folds.
    void setFolded(bool folded, bool animated);
    bool isFolded() const noexcept { return folded_; }
    float widthFor(float height);                           // right now
    float finalWidth(float height);                         // when it has come to rest
    bool isChangingWidth() const noexcept { return fold_.moving(); }

    // ---- Animations that the chain starts
    void assemble();                                        // it is new
    void vanish(float height);                              // it was deleted: crumbles away; isGone() when it is over
    bool isGone() const noexcept { return leaving_ && there_.done(); }
    bool isLeaving() const noexcept { return leaving_; }
    void flash() { outline_.trigger(); requestFrame(); }    // undo and redo show what they have changed
    void setLifted(bool lifted);                            // it is being dragged
    enum class Mark { none, removed, changed };
    void setMark(Mark mark);                                // by the proposal of an AI

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    std::string hintText() override;
    void showMenu(float x, float y);
    void openPresets() { if (preset_.isVisible()) preset_.open(); }
    void openPluginWindow() { owner_.openPluginWindow(device()); }
    bool isPluginWindowOpen() const { return owner_.isPluginWindowOpen(device()); }

private:
    class Power;
    class Compare;
    bool onTitle(float y) const noexcept { return folded_ || y < static_cast<float>(kHeader); }
    void layOutTitle();
    void makeBody();
    void readTitle();
    void languageChanged();
    float titleNeeds() const;                               // width with everything that belongs into the title

    CardOwner& owner_;
    DeviceLink link_;
    std::unique_ptr<DeviceBody> body_;
    std::unique_ptr<Power> power_;
    PresetBox preset_;
    std::unique_ptr<Compare> compare_;
    IconButton menu_;
    DeviceStatus status_;
    std::string title_;
    StackedText foldedTitle_;
    float titleX_ = 0.0f, titleRoom_ = 0.0f;
    bool chinese_ = false;
    float bodyWidth_ = 0.0f, bodyHeight_ = -1.0f;           // the width was worked out for this height

    bool folded_ = false, leaving_ = false, pressed_ = false;
    float leavingFrom_ = 0.0f;
    Mark mark_ = Mark::none;
    Spring fold_{1.0f, 0.16f, 0.9f};                        // 0 folded .. 1 open
    Spring lift_{0.0f, 0.06f}, on_{1.0f, 0.1f}, selected_{0.0f, 0.08f}, hover_{0.0f, 0.08f}, marked_{0.0f, 0.12f};
    Progress there_{0.16f};                                 // appearing or disappearing
    Flash outline_{0.24f};
    float level_ = 0.0f;
};

}  // namespace bitlody::ui
