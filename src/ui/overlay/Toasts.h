#pragma once
// Short messages at the lower edge of the window: what happened, sometimes with a button such as "Undo".
// They never take the keyboard. The newest one is at the bottom; they leave by themselves after a while,
// but not while the pointer rests on them, and errors stay until they are clicked away.
#include "ui/Overlay.h"
#include "ui/overlay/Floating.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

class Toast final : public View {
public:
    Toast(UiContext& context, std::string text, Overlay::Tone tone, std::string actionText, std::function<void()> action, float windowWidth);

    bool isAbout(const std::string& text, Overlay::Tone tone) const { return presence_.shown() && text_ == text && tone_ == tone; }
    void again();                                   // the same message once more: counts instead of repeating it
    void leave();
    bool isShown() const noexcept { return presence_.shown(); }
    bool isGone() const noexcept { return presence_.gone(); }
    bool isError() const noexcept { return tone_ == Overlay::Tone::error; }
    float boxWidth() const noexcept { return w_; }
    float boxHeight() const noexcept { return h_; }
    void place(float centreX, float bottom, bool atOnce);
    double wait() const noexcept;                   // seconds until it leaves; negative: not planned

    void draw(Canvas& c) override;
    void tick(double dt) override;
    bool hitTest(int x, int y) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    RectF box() const { return area().inset(static_cast<float>(kShadowRoom)); }
    RectF actionBox() const;
    Color toneColor() const;

    std::string text_, actionText_;
    Overlay::Tone tone_;
    std::function<void()> action_;
    std::vector<std::string> lines_;
    float w_ = 0, h_ = 0, actionW_ = 0;
    int count_ = 1;
    double stay_ = 4.0, next_ = 4.0, leavesAt_ = -1.0;     // leavesAt_ -1: `next_` seconds from the next frame on
    bool overAction_ = false, pressedAction_ = false;

    Presence presence_{0.15f, 0.10f};
    Spring y_{0.0f, 0.20f, 0.86f};                  // bottom edge of the box in the window
    Spring hover_{0.0f, 0.10f}, press_{0.0f, 0.07f};
    Progress ripple_{0.45f, false};
    Flash bump_{0.25f};
    bool placed_ = false;
};

class ToastStack final : public View {
public:
    explicit ToastStack(UiContext& context) : View(context) {}
    void add(std::string text, Overlay::Tone tone, std::string actionText, std::function<void()> action);
    double wait() const noexcept;                   // seconds until one of them leaves; negative: nothing planned
    int count() const noexcept { return getNumChildComponents(); }

    bool hitTest(int x, int y) override;
    void resized() override { arrange(true); }
    void tick(double dt) override;

private:
    void arrange(bool atOnce);
    std::vector<std::unique_ptr<Toast>> toasts_;    // oldest first
};

}  // namespace bitlody::ui
