#pragma once
// A piece of information in the status bar that can be clicked: a small light or picture and a few words. It stays in
// the background until the pointer is over it, or until there is something to worry about. When the window is narrow
// it says less, and in the end only shows its picture.
#include "ui/controls/Control.h"

#include <functional>
#include <string>

namespace bitlody::ui::statusbar {

class StatusItem final : public Control {
public:
    struct Look {
        std::string icon;                           // empty: a light
        Tint tint = &Theme::textFaint;              // of the picture or light
        float light = 0.0f;                         // how bright the light is while nothing happens, 0..1
        std::string text, brief;                    // brief: with less room. Empty: only the picture
        Tint ink = &Theme::textFaint;               // of the words
        friend bool operator==(const Look& a, const Look& b) { return a.icon == b.icon && a.light == b.light && a.text == b.text && a.brief == b.brief && a.mood == b.mood; }
        enum class Mood { calm, active, worry } mood = Mood::calm;      // says which colours `tint` and `ink` are, because those cannot be compared
    };
    StatusItem(UiContext& context, std::string name);

    void setLook(Look look);
    const Look& look() const noexcept { return look_; }
    void blink() { blink_.trigger(); requestFrame(); }      // something has just arrived
    void setBusy(bool busy);                                // breathes
    void celebrate();                                       // it worked: a few sparks
    std::function<void()> onClick;

    enum class Room { full, brief, picture };
    void setRoom(Room room);
    int widthFor(Room room) const;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

protected:
    std::string describe() const override { return tooltip.substr(0, tooltip.find('\t')); }     // without the keys
    void contextMenu(float x, float y) override;

private:
    const std::string& words() const noexcept;
    Look look_;
    Room room_ = Room::full;
    bool held_ = false, busy_ = false;
    Flash blink_{0.35f};
    Progress change_{0.18f};
    Spring breath_{0.0f, 0.3f};
};

}  // namespace bitlody::ui::statusbar
