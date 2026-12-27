#pragma once
// Services that appear above everything else: menus, popups, dialogs, tooltips, toasts, the value
// bubble next to a turned knob, and drag & drop inside the window. Views use this interface through
// UiContext::overlay; the implementation lives in ui/overlay/. Coordinates are local to `owner`.
#include "ui/View.h"

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

struct MenuItem {
    std::string text;
    std::function<void()> action;
    std::string shortcut;                  // shown on the right, e.g. "Ctrl+D"; use shortcutText() to build it
    std::string icon;                      // icon name or empty
    Color swatch{0, 0, 0, 0};              // small colour dot instead of an icon
    bool enabled = true;
    bool checked = false;
    bool danger = false;                   // deletes something
    bool separator = false;
    std::vector<MenuItem> submenu;
    bool verbatim = false;                 // a user name or path

    static MenuItem line() { MenuItem m; m.separator = true; return m; }
};

struct DialogButton {
    enum class Role { normal, primary, danger, cancel };
    std::string text;
    Role role = Role::normal;
    std::function<void()> action;          // runs after the dialog has closed
};

// Something being dragged from one panel to another.
struct DragItem {
    std::string kind;                      // "device" (built-in type or preset), "plugin", "file", "media"
    Json data;                             // documented where the drag starts; files: {"path": ...}
    std::string label, icon;
    Color color;
};

// Implemented by views that accept drops. Positions are local to the view.
class DropTarget {
public:
    virtual ~DropTarget() = default;
    virtual bool canDrop(const DragItem& item, float x, float y) = 0;     // called while hovering; also updates the preview
    virtual void dragLeft() {}
    virtual void drop(const DragItem& item, float x, float y) = 0;
};

// Implemented by the titles of a menu bar: views with the same parent, from left to right. While the menu of one
// title is open, moving the pointer onto another title opens that menu, and so do the left and right arrow keys.
class MenuBarTitle {
public:
    virtual ~MenuBarTitle() = default;
    virtual void openMenu() = 0;           // calls Overlay::showMenu() with the title as the owner
};

class AiCursor;                            // overlay/AiCursor.h

// Tooltips are shown by the overlay on its own, from View::tooltip (or the hint, for views the size of a control).
// "Undo\tCtrl+Z": what follows the tab is drawn as the shortcut; further lines are drawn dimmer.
class Overlay : public View {
public:
    using View::View;
    enum class Tone { info, success, warning, error };

    virtual void showMenu(std::vector<MenuItem> items, View& owner, RectF anchor) = 0;                 // drops down from a control
    virtual void showContextMenu(std::vector<MenuItem> items, View& owner, float x, float y) = 0;      // at the pointer
    virtual void showPopup(std::unique_ptr<View> content, View& owner, RectF anchor) = 0;              // any view, sized by the caller; closes on Esc or a click outside
    virtual void showDialog(std::string title, std::string message, std::vector<DialogButton> buttons) = 0;
    virtual void showDialog(std::string title, std::unique_ptr<View> content, std::vector<DialogButton> buttons) = 0;
    virtual void askText(std::string title, std::string initial, std::function<void(std::string)> done) = 0;
    virtual void close() = 0;                                                                          // whatever is open
    virtual bool isModal() const = 0;

    virtual void toast(std::string text, Tone tone = Tone::info, std::string actionText = {}, std::function<void()> action = {}) = 0;
    virtual void showValue(View& owner, RectF anchor, std::string text) = 0;                           // stays until hideValue() or the next call
    virtual void hideValue() = 0;

    // Call from mouseDrag() once the pointer has moved a few units. The drag ends with the mouse button.
    virtual void startDrag(DragItem item, View& source) = 0;
    virtual const DragItem* dragging() const = 0;
    virtual void dragMoved(float x, float y) = 0;       // main view coordinates; also used for files dragged in from outside
    virtual void dragEnded(bool dropped) = 0;

    // The whole job of a drag source in one line; call it from every mouseDrag(). Starts the drag once the pointer has
    // moved a few units (makeItem is asked then) and lets it follow the pointer. Unlike startDrag() alone it also
    // follows simulated input, which reaches only the source.
    virtual void dragFrom(View& source, const juce::MouseEvent& e, const std::function<DragItem()>& makeItem) {
        if (dragging() == nullptr && std::hypot(e.position.x - e.mouseDownPosition.x, e.position.y - e.mouseDownPosition.y) >= 3.0f) startDrag(makeItem(), source);
    }
    // True while a menu or popup opened from this view is showing, so that a button can stay lit.
    virtual bool isOpenFor(const View& /*owner*/) const { return false; }
    // The note that marks where the AI is working. Null when there is none.
    virtual AiCursor* aiCursor() { return nullptr; }
};

// "Ctrl+Shift+Z" on Windows and Linux, "⇧⌘Z" on macOS. Write it as "ctrl+shift+z".
std::string shortcutText(const std::string& description);

}  // namespace bitlody::ui
