#pragma once
// The line below the menus that says what the thing under the pointer is and what can be done with it:
//
//     对象 当前值 · 手势 结果 · 手势 结果
//
// The first part is brighter. Keys that are held down light up in the text. When the pointer is over nothing
// in particular it tells what is going on: a recording, an AI at work, the typing keyboard, the last step.
// A hint that is too long for it is also in the status bar, in full.
#include "ui/View.h"

#include <functional>
#include <string>

namespace bitlody::ui::topbar {

class HintLine final : public View {
public:
    struct Line {
        std::string text;
        const char* icon = "info";
        Color Theme::*tint = &Theme::textFaint;              // of the icon
        bool strong = false;                                 // the icon and the first part have the colour
    };
    explicit HintLine(UiContext& context);
    // What to say while the pointer is over nothing in particular. Asked with every frame, so it returns something that
    // is kept, and makes a new text only when there is something new to say.
    std::function<const Line&()> idle;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void visibilityChanged() override;

private:
    Line shown_, hovered_;
    float length_ = 0.0f;                                    // of the hint
    Progress change_{0.10f};
};

}  // namespace bitlody::ui::topbar
