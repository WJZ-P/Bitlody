#pragma once
// Base class of everything visible. JUCE components give us the tree, hit testing, mouse, keyboard
// focus and input methods; drawing goes through our own Canvas instead of juce::Graphics.
//
// One component unit is one point at 100% interface scale. Bounds are integers; content may be drawn at
// fractional positions while it moves.
#include "gfx/Canvas.h"
#include "ui/Anim.h"
#include "ui/UiContext.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>
#include <vector>

namespace bitlody::ui {

using gfx::Align;
using gfx::Canvas;
using gfx::RectF;

class View : public juce::Component {
public:
    explicit View(UiContext& context) : ui(context) { setWantsKeyboardFocus(false); }

    // ---- Override these. Coordinates are local: (0,0) is the top-left corner of the view.
    virtual void draw(Canvas&) {}                 // before the children
    virtual void drawOver(Canvas&) {}             // after the children
    virtual void tick(double /*dt*/) {}           // once per produced frame while visible, before any drawing: advance animations, poll meters
    // Text for the line below the menus while the mouse is over the view; for a control also the tooltip when `tooltip` is empty.
    virtual std::string hintText() { return hint; }

    std::string hint;                             // e.g. "拖动改变音量 · 双击复位 · Shift 微调"
    std::string tooltip;                          // shown after a short delay; usually the name plus the shortcut
    std::string id;                               // stable name for ui_layout, tests and AIs, e.g. "transport.play"

    // ---- Animated displacement that does not affect layout or hit testing.
    float slideX = 0.0f, slideY = 0.0f, opacity = 1.0f;

    // ---- Helpers
    // (MSVC does not compare a SafePointer with a const View*, hence getComponent.)
    void requestFrame() noexcept { ui.requestFrame(); }
    RectF area() const noexcept { return {0, 0, static_cast<float>(getWidth()), static_cast<float>(getHeight())}; }
    RectF areaIn(const juce::Component& ancestor) const;       // own bounds in the coordinates of an ancestor
    bool isHovered() const noexcept { return ui.hovered.getComponent() == this; }                    // the pointer is directly over this view
    bool isHoveredWithin() const { return ui.hovered != nullptr && (ui.hovered.getComponent() == this || isParentOf(ui.hovered)); }
    bool isPressed() const noexcept { return ui.pressed.getComponent() == this; }                    // holds the mouse button since it went down here
    // Keyboard focus. Unhandled keys travel up through the parents to the main view.
    void takeFocus();
    void dropFocus();
    bool hasFocus() const noexcept { return ui.focused.getComponent() == this; }
    const Theme& theme() const noexcept { return *ui.theme; }

    // Input arrives through the usual JUCE virtuals (mouseDown, mouseDrag, mouseWheelMove, keyPressed...).
    // They ask for a frame by default; call the base version or requestFrame() yourself.
    void mouseEnter(const juce::MouseEvent&) override { requestFrame(); }
    void mouseExit(const juce::MouseEvent&) override { requestFrame(); }
    void mouseMove(const juce::MouseEvent&) override {}
    void mouseDown(const juce::MouseEvent&) override { requestFrame(); }
    void mouseDrag(const juce::MouseEvent&) override { requestFrame(); }
    void mouseUp(const juce::MouseEvent&) override { requestFrame(); }

    void paint(juce::Graphics&) final {}          // never used

    UiContext& ui;

private:
    JUCE_DECLARE_NON_COPYABLE(View)
};

// Exact (fractional) mouse position in units.
inline float mouseX(const juce::MouseEvent& e) noexcept { return e.position.x; }
inline float mouseY(const juce::MouseEvent& e) noexcept { return e.position.y; }

// Advances and draws a tree of views. Views outside the clip are skipped; so are invisible ones.
void tickTree(View& root, double dt);
void drawTree(View& root, Canvas& canvas);

// Text helpers between the UTF-8 strings of the core and JUCE.
inline juce::String toJuce(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }
inline std::string fromJuce(const juce::String& s) { return s.toStdString(); }

}  // namespace bitlody::ui
