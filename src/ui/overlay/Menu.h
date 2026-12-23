#pragma once
// Menus. A MenuFloater shows a chain of panels: the menu and the submenus that are open. They can be used
// by clicking, by pressing, dragging and releasing as in native menus, and with the keyboard: arrows,
// Home/End, Enter, Esc, and typing the beginning of an item (or of its pinyin). Space is left to the
// transport unless it belongs to such a word.
#include "ui/Overlay.h"
#include "ui/overlay/Floater.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui {

class MenuFloater;

// One level of an open menu. Draws its rows itself; the row views only catch the mouse and carry the ids
// ("menu.2", "menu.2.0") for tests and AIs.
class MenuPanel final : public View {
public:
    MenuPanel(MenuFloater& menu, UiContext& context, const std::vector<MenuItem>& items, std::string path);
    ~MenuPanel() override;

    float idealWidth() const noexcept { return idealWidth_; }
    float idealHeight() const noexcept { return idealHeight_; }
    void place(const Placed& place, bool atOnce);
    RectF box() const;                                      // in the window
    RectF rowBox(int row) const;                            // in the window
    static float rowInset() noexcept;                       // from the top of the box to the first row

    const std::vector<MenuItem>& items() const noexcept { return items_; }
    bool canSelect(int row) const noexcept;
    int rowAt(float x, float y) const;                      // window coordinates; -1 between rows and outside
    int nextRow(int from, int direction) const;             // the next one that can be selected, around the ends; -1: none
    int edgeRow(bool last) const { return nextRow(last ? 0 : static_cast<int>(items_.size()) - 1, last ? -1 : 1); }
    int selected() const noexcept { return selected_; }
    void select(int row, bool scrollTo);
    void flash(int row, float x, float y);                  // the choice has been made; window coordinates
    void scrollBy(float units, bool smooth);
    int scrollDirection(float x, float y) const;            // -1/1 over the arrows of a long menu
    void leave(bool atOnce);
    bool isGone() const noexcept { return presence_.gone(); }

    int openRow = -1;                                       // whose submenu is open
    void draw(Canvas& c) override;
    void tick(double dt) override;
    bool hitTest(int x, int y) override;
    void mouseEnter(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    class Row;
    RectF localBox() const { return area().inset(static_cast<float>(kShadowRoom)); }
    float maxScroll() const noexcept;
    void placeRows();
    void drawItems(Canvas& c, RectF box);

    MenuFloater& menu_;
    const std::vector<MenuItem>& items_;                    // belongs to the floater
    const std::string path_;
    std::vector<float> tops_;                               // one more than items: the last is the height of all rows
    std::vector<std::unique_ptr<Row>> rows_;
    View rowsArea_;                                         // clips the rows while they scroll
    float idealWidth_ = 0, idealHeight_ = 0, textX_ = 0;
    bool iconColumn_ = false;

    int selected_ = -1;
    Edge from_ = Edge::top;
    Presence presence_{0.12f, 0.075f};
    Spring scroll_{0.0f, 0.13f};
    Spring markY_{0.0f, 0.085f}, markH_{0.0f, 0.085f}, mark_{0.0f, 0.08f};      // the highlight glides from row to row
    bool markAtOnce_ = true;
    int flashRow_ = -1;
    float flashX_ = 0, flashY_ = 0;
    Progress flash_{0.16f};
};

struct MenuPlace {
    RectF anchor;                           // window coordinates; for context menus an empty rectangle at the pointer
    bool atPointer = false;
    bool atOnce = false;                    // without animation: moving along a menu bar
    bool buttonHeld = false;                // opened while a mouse button is down
};

class MenuFloater final : public Floater {
public:
    MenuFloater(OverlayView& host, UiContext& context, std::vector<MenuItem> items, MenuPlace place);

    // ---- The pointer, in window coordinates. From the rows, and from gestures that began outside.
    void pointerMoved(float x, float y);
    void pointerPressed(float x, float y);
    void pointerReleased(float x, float y);                 // of a press inside the menu
    void gestureMoved(float x, float y);                    // the press that opened the menu goes on
    void gestureReleased(float x, float y, bool moved);
    void pointerEvent(const juce::MouseEvent& e);           // entered or moved, over any part of the menu

    void opened() override;
    void windowResized() override;
    void closing() override;
    bool closesWithFocusLoss() const override { return true; }
    std::string hintText() override { return ui.tr("↑↓ choose · Enter runs · Esc closes", "↑↓ 选择 · Enter 执行 · Esc 关闭"); }
    void mouseEnter(const juce::MouseEvent& e) override { pointerEvent(e); }
    void mouseMove(const juce::MouseEvent& e) override { pointerEvent(e); }
    void mouseDown(const juce::MouseEvent& e) override { pointerPressed(mouseX(e), mouseY(e)); }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
    bool keyPressed(const juce::KeyPress& key) override;
    void tick(double dt) override;

private:
    int levels() const noexcept { return static_cast<int>(panels_.size()); }
    int levelAt(float x, float y) const;                    // topmost panel under a point, -1: none
    void hover(int level, int row);
    void openSubmenu(int level, int row, bool selectFirst);
    void closeFrom(int level);
    void choose(int level, int row, float x, float y);
    bool typeAhead(juce::juce_wchar character);
    bool switchTitle(float x, float y);
    void stepTitle(int direction);

    std::vector<MenuItem> items_;
    MenuPlace place_;
    std::vector<std::unique_ptr<MenuPanel>> panels_;        // the menu itself first
    std::vector<std::unique_ptr<MenuPanel>> leaving_;

    bool followsGesture_, pressedInside_ = false;
    bool resting_ = false;                                  // the pointer has not moved since the menu came up or a key was used
    float pointerX_ = -1000.0f, pointerY_ = -1000.0f;
    float apexX_ = 0, apexY_ = 0;                           // where the pointer was a moment ago, for its direction
    struct Pending { int level, row; };
    std::optional<Pending> crossing_;                       // row the pointer crosses on its way to the submenu
    double crossingFor_ = 0.0;
    double submenuIn_ = -1.0;                               // seconds until the submenu of the selected row opens
    int scrolling_ = 0, scrollingLevel_ = 0;                // over an arrow of a long menu
    std::string typed_;
    juce::uint32 typedAt_ = 0;
};

}  // namespace bitlody::ui
