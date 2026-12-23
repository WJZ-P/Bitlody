#pragma once
// What the window itself draws above its panels: the corners of the panel that has the keyboard, the frame that says
// what happens to a file when it is dropped, and the ring that points to an object. Never takes the mouse.
#include "ui/View.h"

#include <optional>
#include <string>

namespace bitlody::ui {

class WindowMarks final : public View {
public:
    explicit WindowMarks(UiContext& context);

    // The panel with the keyboard. The marks travel when it is another one than before, and stay with it otherwise.
    // They are drawn only in `visible`: a panel that floats above the others hides those of what lies below it.
    void setActive(const View* panel, RectF area, RectF visible);
    void showDrop(const std::string& icon, const std::string& text);
    void hideDrop();
    void point(RectF area, Color color);            // "here": a ring that spreads and fades
    RectF pointed() const noexcept { return target_; }          // where it pointed last

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    RectF corners() const;
    const View* panel_ = nullptr;                   // only compared
    RectF from_, to_, visible_;
    Progress travel_{0.14f};
    Spring drop_{0.0f, 0.12f};
    std::string dropIcon_, dropText_;
    RectF target_;
    Color targetColor_;
    Progress ring_{0.9f};
};

}  // namespace bitlody::ui
