#pragma once
// The implementation of Overlay. It fills the window above all panels and is transparent to the mouse
// unless something is open. Holds a stack of floaters (menus, popups, dialogs, the palette) with the toasts among
// them, and above all these the tooltip, the value bubble and whatever is being dragged.
//
// Nothing here draws or asks for frames while nothing moves: waiting (for a tooltip, for a toast to
// leave) is done with one timer that asks for a single frame when the time has come.
#include "ui/Overlay.h"
#include "ui/overlay/Bubble.h"
#include "ui/overlay/DragLayer.h"
#include "ui/overlay/Floater.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/overlay/Toasts.h"

#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

class MenuFloater;
struct PaletteOffer;                                        // CommandPalette.h

class OverlayView final : public Overlay, private juce::AsyncUpdater {
public:
    OverlayView(UiContext& context, View& root);
    ~OverlayView() override;

    // ---- Overlay
    void showMenu(std::vector<MenuItem> items, View& owner, RectF anchor) override;
    void showContextMenu(std::vector<MenuItem> items, View& owner, float x, float y) override;
    void showPopup(std::unique_ptr<View> content, View& owner, RectF anchor) override;
    void showDialog(std::string title, std::string message, std::vector<DialogButton> buttons) override;
    void showDialog(std::string title, std::unique_ptr<View> content, std::vector<DialogButton> buttons) override;
    void askText(std::string title, std::string initial, std::function<void(std::string)> done) override;
    void close() override;
    bool isModal() const override;
    bool isOpenFor(const View& owner) const override;
    void toast(std::string text, Tone tone, std::string actionText, std::function<void()> action) override;
    void showValue(View& owner, RectF anchor, std::string text) override;
    void hideValue() override;
    void startDrag(DragItem item, View& source) override;
    void dragFrom(View& source, const juce::MouseEvent& e, const std::function<DragItem()>& makeItem) override;
    const DragItem* dragging() const override { return drag_.item(); }
    void dragMoved(float x, float y) override { drag_.move(x, y); }
    void dragEnded(bool dropped) override { drag_.end(dropped); }
    AiCursor* aiCursor() override { return aiCursor_; }

    // ---- For the parts of this library
    View& root() noexcept { return root_; }
    Shortcuts& shortcuts() noexcept { return shortcuts_; }
    void setAiCursor(AiCursor* cursor) noexcept { aiCursor_ = cursor; }
    Signal<PaletteOffer&> paletteOpening;                   // whoever has something to offer in the command palette
    // Puts a floater on the stack and gives it the keyboard. Closes what is open, except for what contains `owner`.
    void open(std::unique_ptr<Floater> floater, View* owner);
    // Starts the way out of a floater and gives the keyboard back. Closing it twice is harmless.
    void close(Floater& floater);
    Floater* top() const noexcept;                          // the newest one that is still open
    // Views that may still be running a handler of their own are deleted a moment later.
    void deleteLater(std::unique_ptr<View> view);
    // Rectangle of a view in the coordinates of the window.
    RectF inWindow(const juce::Component& view, RectF local) const;
    // The panel or control under a point, looking through the overlay. In an open popup or dialog, what lies there.
    juce::Component* below(float x, float y) const;
    // Something is being dragged out of `source`, or that is over: a popup that holds the source steps aside meanwhile.
    void dragStarted(View& source);
    void dragStopped(View* source, bool landed);
    double wait() const noexcept;                           // seconds until something is due while nothing moves; negative: nothing is

    // ---- View
    bool hitTest(int x, int y) override;
    void resized() override;
    void tick(double dt) override;
    void draw(Canvas& c) override;

private:
    // Mouse events of the whole window: gestures that began in a panel (a drag, a press on a menu title)
    // keep belonging to that panel, but the overlay has to follow them.
    struct Gestures final : juce::MouseListener {
        explicit Gestures(OverlayView& o) : overlay(o) {}
        void mouseDown(const juce::MouseEvent&) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
        OverlayView& overlay;
    };
    struct Alarm final : juce::Timer {
        explicit Alarm(UiContext& context) : ui(context) {}
        void timerCallback() override { stopTimer(); ui.requestFrame(); }
        UiContext& ui;
    };
    void showDialogWith(std::string title, std::string message, std::unique_ptr<View> content, std::vector<DialogButton> buttons);

    void handleAsyncUpdate() override { graveyard_.clear(); }
    void openMenu(std::vector<MenuItem> items, View& owner, RectF anchor, bool atPointer);
    bool ownerIsGone(const Floater& floater) const;
    void giveFocusBack(Floater& floater);
    void updateHint();
    MenuFloater* openMenuFloater() const;

    View& root_;
    Shortcuts shortcuts_;
    std::vector<std::unique_ptr<Floater>> stack_;           // oldest first; includes those on their way out
    Bubbles bubbles_;
    DragLayer drag_;
    ToastStack toasts_;
    std::vector<std::unique_ptr<View>> graveyard_;
    AiCursor* aiCursor_ = nullptr;
    Gestures gestures_{*this};
    Alarm alarm_{ui};
};

}  // namespace bitlody::ui
