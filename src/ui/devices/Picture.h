#pragma once
// A display of a device panel: a dark screen with a drawing of what the device does, in the colour of the
// track. Pictures are drawn from Param::shown(), so they glide when a preset or an undo changes everything at
// once, and they only work out their curves again when something has changed.
//
//     class Shaper final : public Picture {
//         void drawPicture(Canvas& c, RectF plot) override {
//             if (isStale()) sample(line_, plot, [&](float x) { return ...; });     // x, y: 0..1
//             drawCurve(c, plot, line_, ink());
//         }
//     };
#include "ui/controls/Control.h"
#include "ui/devices/DeviceLink.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::ui {

// The dark screen that pictures are drawn on.
void drawScreen(Canvas& c, const Theme& theme, RectF r);

// The colours on a screen. Screens are dark in every theme; in a light one, lines and text that suit the panels
// around them would be wrong, so they are derived from the screen itself.
const Theme& screenTheme(const Theme& theme);

class Picture : public Control {
public:
    explicit Picture(DeviceLink& link);
    void draw(Canvas& c) final;
    void tick(double dt) override;
    void resized() override { seen_ = 0; }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool face = true;                                       // false: only the drawing, to lay it over something else

protected:
    // Inside of the frame and clipped to it.
    virtual void drawPicture(Canvas& c, RectF plot) = 0;
    virtual RectF plotArea() const { return area().inset(6.0f, 5.0f); }
    // Alt and the wheel; false: not used here. Changes to the song need no release(): turning without a pause is one gesture.
    virtual bool wheel(const juce::MouseEvent&, float /*notches*/) { return false; }

    using Line = std::vector<gfx::Point>;
    bool isStale();                                         // the curves have to be worked out again. Asks once per frame
    void sample(Line& line, RectF plot, const std::function<float(float x)>& y, float step = 1.5f) const;
    void drawCurve(Canvas& c, RectF plot, const Line& line, Color color, float from = 0.0f, float strength = 0.30f, float width = 1.8f) const;     // from: y (0..1) down to which it is filled, strength 0: not
    void stroke(Canvas& c, const Line& line, Color color, float width) const;   // a line without a filling
    static void fillTo(Canvas& c, const Line& line, float y, Color color);      // the area between a curve and a height, on both sides of it
    void drawGrid(Canvas& c, RectF plot, int columns, int rows) const;
    void drawDot(Canvas& c, float x, float y, Color color, float radius = 3.2f) const;       // a light that moves
    void drawHandle(Canvas& c, float x, float y, Color color, float hover, float held, std::string_view label = {}) const;       // to take hold of
    void note(Canvas& c, RectF plot, std::string_view text, Align align = Align::left, bool below = false) const;                 // small dim text in a corner

    const Theme& theme() const noexcept { return screenTheme(Control::theme()); }      // instead of that of the panel
    Color ink() const { return link_.tint.in(theme()).lighter(theme().dark ? 0.06f : 0.0f); }
    float level() const noexcept;                           // 0..1, how loud the output is right now
    DeviceLink& link_;

private:
    std::uint64_t seen_ = 0;
    double wheelRests_ = 0.0;                               // seconds until the wheel has stopped
    float width_ = 0.0f, height_ = 0.0f, scale_ = 0.0f;
    float drawnScale_ = 1.0f;
    mutable Line stroke_;
};

// A picture with handles to drag. The owner says where they are and what moving them means.
class HandlePicture : public Picture {
public:
    explicit HandlePicture(DeviceLink& link) : Picture(link) {}
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

protected:
    // The parameters that a handle moves, two at most.
    class Targets {
    public:
        Targets() = default;
        Targets(std::initializer_list<Param> params) noexcept {
            for (const Param& p : params)
                if (count_ < list_.size()) list_[count_++] = p;
        }
        const Param* begin() const noexcept { return list_.data(); }
        const Param* end() const noexcept { return list_.data() + count_; }

    private:
        std::array<Param, 2> list_{};
        std::size_t count_ = 0;
    };
    struct Name { const char* en = ""; const char* zh = ""; };
    struct Handle {
        float x = 0.0f, y = 0.0f;                           // 0..1 of the plot, y upwards
        Targets params;
        Name name = {};                                     // for undo when there are two parameters
        bool row = false, column = false;                   // a line across the picture that can be taken anywhere; row: at y, column: at x
    };
    // Adds the handles that there are now, always in the same order. Asked with every frame, so it should not allocate.
    virtual void layHandles(std::vector<Handle>& all) = 0;
    virtual void moveHandle(int handle, float x, float y) = 0;   // where it should be now, 0..1
    virtual void doubleClicked(int handle);                 // back to the defaults, as with knobs
    virtual std::string textOf(int handle);                 // its values, for the bubble and the hint
    virtual void pressedBeside(const juce::MouseEvent&) {}  // no handle there
    void drawHandles(Canvas& c, RectF plot);
    const std::vector<Handle>& handles();                   // as they are now; valid until the next call
    int active() const noexcept { return held_ >= 0 ? held_ : over_; }
    int held() const noexcept { return held_; }
    float glow(int handle) const noexcept { return handle < static_cast<int>(glow_.size()) ? glow_[static_cast<std::size_t>(handle)].value() : 0.0f; }
    float handleReach = 11.0f;

private:
    int find(float x, float y);
    void showValue(int handle);
    int over_ = -1, held_ = -1;
    float grabX_ = 0.0f, grabY_ = 0.0f, x_ = 0.0f, y_ = 0.0f, lastX_ = 0.0f, lastY_ = 0.0f;
    std::vector<Handle> handles_;
    std::vector<Spring> glow_;
};

}  // namespace bitlody::ui
