#pragma once
// The two small boxes that explain things without ever being in the way: the tooltip, and the value next to a
// knob that is being turned. Neither takes any input.
#include "ui/overlay/Floating.h"

#include <string>
#include <vector>

namespace bitlody::ui {

class OverlayView;

class Bubble final : public View {
public:
    enum class Kind { tooltip, value };
    Bubble(UiContext& context, Kind kind);

    // `anchor` in window coordinates. Showing it again moves it and changes the text without a new entrance.
    void show(const std::string& text, RectF anchor, RectF window, bool atOnce);
    void hide(bool atOnce = false);
    bool isShown() const noexcept { return presence_.shown(); }

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    struct Line { std::string text; bool dim = false; };
    void setText(const std::string& text);

    const Kind kind_;
    Presence presence_;
    std::string source_;                    // the text as given
    std::vector<Line> lines_;
    std::string shortcut_;                  // what followed a tab in the first line
    float w_ = 0, h_ = 0;
    Edge from_ = Edge::top;
};

// Decides when the bubbles come and go.
class Bubbles {
public:
    Bubbles(OverlayView& host, UiContext& context);
    void addTo(View& parent);
    juce::Component* lowest() noexcept { return &value_; }          // the one that was added first

    void tick();                            // once per frame, before the bubbles are drawn
    double wait() const noexcept { return wait_; }      // seconds until tick() has something to do, negative: nothing planned
    void muteTooltip();                     // something else has the attention: not again before the pointer moved on

    void showValue(View& owner, RectF anchor, std::string text);
    void hideValue() noexcept;

private:
    View* tooltipTarget() const;
    void tickTooltip();
    void tickValue();

    OverlayView& host_;
    UiContext& ui_;
    Bubble tooltip_, value_;
    double wait_ = -1.0;

    juce::Component::SafePointer<View> target_;         // the pointer rests on it
    double since_ = 0.0, hiddenAt_ = -10.0;
    bool muted_ = false, warm_ = false;

    juce::Component::SafePointer<View> valueOwner_;
    RectF valueAnchor_;
    std::string valueText_;
    bool valueWanted_ = false, valueLeaving_ = false;
    double valueUntil_ = -1.0;
};

}  // namespace bitlody::ui
