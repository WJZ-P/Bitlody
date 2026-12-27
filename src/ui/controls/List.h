#pragma once
// Long lists. Both draw only the rows that are visible, so a hundred thousand of them are no problem.
//
//     auto list = std::make_unique<ListView>(ui);
//     list->rowAt = [this](int i) { ListRow r; r.text = files[i].name; r.icon = "file-audio"; return r; };
//     list->onActivate = [this](int i) { load(files[i]); };
//     list->setRowCount(static_cast<int>(files.size()));
//
// Keys: arrows, Page Up/Down, Home/End, Enter to activate, letters to jump to a name; with multiSelect also
// Shift and Ctrl/Cmd as in every file manager. Rows can be dragged out when dragItem is set.
#include "ui/controls/Control.h"
#include "ui/controls/Scroll.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace bitlody::ui {

// A row in the standard look.
struct ListRow {
    std::string text;
    std::string icon;
    std::optional<Tint> iconTint;                // default: like dim text
    std::string detail;                          // small, at the right end
    std::string trailing;                        // an icon at the right end that can be clicked, see onTrailing: "star"
    bool trailingOn = false;                     // always visible and filled; otherwise it appears under the pointer
    bool strong = false;
    bool dim = false;                            // not available right now
    bool header = false;                         // a heading between the rows, cannot be selected
    int depth = 0;                               // set by TreeView
    enum class Fold { none, closed, open } fold = Fold::none;
    bool verbatim = false;
};

class ListView : public Control {
public:
    explicit ListView(UiContext& context);

    // ---- Content
    std::function<ListRow(int row)> rowAt;       // asked for the visible rows, for every picture
    void setRowCount(int count);                 // call it when the rows changed. Keeps scroll position and selection as far as they still exist
    int rowCount() const noexcept { return count_; }
    float rowHeight = 23.0f;
    struct RowPaint { int row; RectF area; float hover, chosen; bool focused; };         // hover, chosen: 0..1
    std::function<void(Canvas& c, const RowPaint& paint)> paintRow;                       // instead of the standard look; it may call drawRow()
    void drawRow(Canvas& c, const RowPaint& paint, const ListRow& row) const;
    Caption emptyText;                           // shown when there are no rows
    std::string emptyIcon;
    bool sunken = false;                         // draws a sunken face behind the rows
    std::optional<Tint> edge;                    // colour behind the list: rows fade into it where there is more. Not needed for a sunken one

    // ---- Selection. set...() functions do not call back.
    bool multiSelect = false;
    int current() const noexcept { return cursor_; }                                      // the row of the keyboard, -1: none
    const std::vector<int>& selection() const noexcept { return selection_; }             // ascending
    bool isSelected(int row) const noexcept;
    void setSelection(std::vector<int> rows);
    void setCurrent(int row, bool reveal = true);                                         // selects just this one
    void reveal(int row, bool smooth = true);
    void scrollToTop() { scroll_.moveTo(0.0, false); requestFrame(); }

    // ---- What the user does
    std::function<void()> onSelect;                                                       // the selection changed
    std::function<void(int row)> onActivate;                                              // double click or Enter
    std::function<void(int row)> onTrailing;                                              // the icon at the end was clicked
    std::function<void(int row, float x, float y)> onRowMenu;                             // right click, after selecting the row; -1: beside all rows
    std::function<std::optional<DragItem>(int row)> dragItem;                             // asked when a drag begins; nothing: this row stays
    std::function<void(int row)> onHover;                                                 // -1: none. Runs while a frame is made: do not delete views
    bool typeToFind = true;

    int rowAtY(float y) const noexcept;                                                   // -1: none
    RectF rowArea(int row) const noexcept;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    void contextMenu(float x, float y) override;
    void tabbedInto() override;
    std::string describe() const override { return tooltip; }

    // ---- For TreeView
    virtual void rowPressed(int /*row*/, float /*x*/, juce::ModifierKeys /*mods*/) {}      // after it was selected
    virtual bool canActivate(int /*row*/) const { return true; }
    virtual float shiftOf(int /*row*/) const { return 0.0f; }                              // while a folder opens or closes
    virtual int hiddenRows() const { return 0; }                                           // more rows than fit may be visible while they move
    void rowsMoved(int from, int by);                                                      // selection follows rows that were inserted or removed
    void moveTo(int row, bool extend, bool keepSelection = false);                         // as the arrow keys do
    float caretX(int depth) const noexcept;
    double scrollPosition() const noexcept { return scroll_.position(); }

private:
    struct Glow { int row; Spring hover{0.0f, 0.09f}, chosen{0.0f, 0.11f}; };
    ListRow ask(int row) const { return rowAt ? rowAt(row) : ListRow(); }
    void pick(int row, juce::ModifierKeys mods);
    void changeSelection(std::vector<int> rows);
    void updateExtent();
    int nextSelectable(int from, int direction) const;
    bool find(juce::juce_wchar character);
    RectF trailingArea(RectF row) const noexcept { return {row.right() - 24.0f, row.y, 24.0f, row.h}; }

    int count_ = 0, cursor_ = -1, anchor_ = -1, over_ = -1, pressedRow_ = -1, rippleRow_ = -1;
    std::vector<int> selection_;
    std::vector<Glow> glows_;
    bool snapGlows_ = true, collapseOnRelease_ = false, asked_ = false;
    std::optional<DragItem> dragged_;
    float pointerX_ = -1.0f, pointerY_ = -1.0f;
    juce::String typed_;
    double typedFor_ = 0.0;
    Scroller scroll_;
    ScrollBar bar_{ui, scroll_, true};
};

struct TreeItem {
    std::string key;                             // unique in the whole tree, e.g. a path
    ListRow row;
    bool folder = false;
};

// Folders in folders. Asks for the content of a folder when it is opened. All callbacks of ListView work
// with rows as they are at that moment; itemAt() says what is there.
class TreeView : public ListView {
public:
    explicit TreeView(UiContext& context);

    std::function<std::vector<TreeItem>(const std::string& folder)> childrenOf;           // "": the top level
    void reload();                               // asks for everything again; open folders, selection and position stay

    const TreeItem& itemAt(int row) const { return rows_[static_cast<std::size_t>(row)].item; }
    int rowOf(const std::string& key) const noexcept;                                     // -1: not visible
    void setOpen(const std::string& key, bool open, bool animated = true);
    bool isOpen(const std::string& key) const { return open_.count(key) > 0; }
    std::vector<std::string> openFolders() const;                                         // to remember them
    void setOpenFolders(const std::vector<std::string>& keys);
    std::vector<std::string> selectedKeys() const;
    void setCurrentKey(const std::string& key, bool reveal = true);

    void tick(double dt) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    void rowPressed(int row, float x, juce::ModifierKeys mods) override;
    bool canActivate(int row) const override { return !itemAt(row).folder; }
    float shiftOf(int row) const override;
    int hiddenRows() const override;

private:
    struct Row { TreeItem item; int depth = 0; };
    void append(const std::string& folder, int depth, std::vector<Row>& out) const;
    void toggle(int row);
    std::vector<Row> rows_;
    std::unordered_set<std::string> open_;
    int foldRow_ = -1, foldCount_ = 0;           // the folder that is opening or closing, and its rows
    bool opening_ = false;
    Progress fold_{0.16f};
};

}  // namespace bitlody::ui
