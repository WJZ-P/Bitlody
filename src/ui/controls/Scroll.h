#pragma once
// Scrolling: the motion (Scroller), the soft bar (ScrollBar) and a view that scrolls its content.
//
//     auto view = std::make_unique<ScrollView>(ui);
//     view->contentHeight = [this](int width) { return layOut(width); };     // or give the content a size
//     view->setContent(std::make_unique<Sheet>(ui));
//
// Views that draw rows on their own (lists, the piano roll) use a Scroller and a ScrollBar directly.
#include "ui/View.h"
#include "ui/controls/Control.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>

namespace bitlody::ui {

// ---- What a wheel event means. Mice send notches, trackpads tiny steps, and every system its own numbers.
// Distance in units for scrolling: about 70 per notch, one to one for trackpads. `delta` is wheel.deltaX or deltaY.
float wheelDistance(float delta, const juce::MouseWheelDetails& wheel) noexcept;
// Notches of a classic wheel for changing values, positive when turned away from the user, whatever the
// scroll direction setting. Takes the larger axis, because Shift turns the wheel sideways on macOS.
float wheelNotches(const juce::MouseWheelDetails& wheel) noexcept;

// Position along one axis. moveTo() glides like everything else in the interface; trackpads move it directly.
class Scroller {
public:
    void setExtent(double content, double view) noexcept;       // lengths in units
    double content() const noexcept { return content_; }
    double view() const noexcept { return view_; }
    double limit() const noexcept { return std::max(0.0, content_ - view_); }
    bool canScroll() const noexcept { return limit() > 0.5; }

    double position() const noexcept { return target_ + rest_; }    // where it is now
    double target() const noexcept { return target_; }              // where it is going
    void moveTo(double position, bool smooth) noexcept;
    void moveBy(double distance, bool smooth) noexcept;
    // Moves just enough to show [from, to] with a margin around it.
    void reveal(double from, double to, double margin, bool smooth) noexcept;

    bool moving() const noexcept { return rest_ != 0.0; }
    bool step(double dt) noexcept;                                  // true while moving
    void finish() noexcept { rest_ = velocity_ = 0.0; }             // arrives at once

private:
    double content_ = 0.0, view_ = 0.0, target_ = 0.0, rest_ = 0.0, velocity_ = 0.0;
};

// A thin soft bar at the edge of its parent. Appears while something scrolls and while the pointer is over
// the parent, and lets clicks through when it is not there.
class ScrollBar final : public View {
public:
    static constexpr int kThickness = 10;
    ScrollBar(UiContext& context, Scroller& scroller, bool vertical = true);

    std::function<void()> onMove;               // the user moved the bar
    void wake() { awake_ = 0.9; requestFrame(); }    // something scrolled: show up for a moment
    bool isDragged() const noexcept { return grab_.has_value(); }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    bool hitTest(int x, int y) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    struct Thumb { float at, length; };
    Thumb thumb() const noexcept;
    float along(const juce::MouseEvent& e) const noexcept { return vertical_ ? mouseY(e) : mouseX(e); }
    Scroller& scroller_;
    const bool vertical_;
    std::optional<float> grab_;                 // where on the thumb it was taken
    double awake_ = 0.0;
    Spring shown_{0.0f, 0.16f}, wide_{0.0f, 0.12f};
};

class ScrollView : public View {
public:
    explicit ScrollView(UiContext& context);

    // The view that moves. It is as wide as the scroll view unless `horizontal` is set. Its height comes from
    // contentHeight(width) or, without that, from whoever sizes it.
    void setContent(std::unique_ptr<View> content);
    View* content() const noexcept { return content_.get(); }
    std::function<int(int width)> contentHeight;
    void layOut();                              // call when contentHeight() would give another answer now
    bool horizontal = false;                    // also scrolls sideways
    std::optional<Tint> edge;                   // colour of the background: content fades into it where there is more

    // Runs when the visible part changed, while the frame is being made: move and fill things, but do not delete views.
    std::function<void(RectF visible)> onScroll;
    RectF visibleArea() const noexcept;         // in the coordinates of the content
    void scrollTo(float x, float y, bool smooth = true);
    void reveal(RectF area, float margin = 12.0f, bool smooth = true);
    // The wheel or the bar moved it a moment ago. Knobs that come under the pointer then leave the wheel alone.
    bool isScrolling() const noexcept { return hold_ > 0.0; }

    void tick(double dt) override;
    void drawOver(Canvas& c) override;
    void resized() override;
    void childBoundsChanged(juce::Component* child) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    void updateExtent();
    void placeContent();
    std::unique_ptr<View> content_;
    Scroller x_, y_;
    ScrollBar barX_{ui, x_, false}, barY_{ui, y_, true};
    juce::Component::SafePointer<juce::Component> lastFocus_;
    RectF reported_;
    double hold_ = 0.0;
    float scale_ = 1.0f;                        // of the last picture: content sits on whole pixels
    bool placing_ = false;
};

}  // namespace bitlody::ui
