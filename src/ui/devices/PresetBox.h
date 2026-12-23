#pragma once
// The preset of a device in the title of its card: the name with arrows to the one before and behind it. A
// click opens the list, which plays every preset that is selected: Return keeps it, Esc brings the old sound back.
#include "ui/controls/Control.h"
#include "ui/devices/DeviceActions.h"
#include "ui/devices/DeviceLink.h"

#include <memory>
#include <string>

namespace bitlody::ui {

class PresetBox final : public Control {
public:
    explicit PresetBox(DeviceLink& link);
    void deviceChanged();                       // reads name and preset again
    void step(int by);
    void open();
    int idealWidth() const;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

protected:
    std::string describe() const override;
    void languageChanged() override { deviceChanged(); }

private:
    enum Part { none, previous, name, next };
    static constexpr float kArrow = 17.0f;
    Part partAt(float x) const noexcept;
    DeviceLink& link_;
    std::string text_, before_;
    bool modified_ = false, named_ = false;
    Part over_ = none, pressed_ = none;
    float notches_ = 0.0f;
    int direction_ = 1;
    Progress swap_{0.16f};
    Spring open_{0.0f, 0.12f};
};

// The list. Owned by the overlay while it is open.
std::unique_ptr<View> createPresetList(UiContext& ui, DeviceId device);

}  // namespace bitlody::ui
