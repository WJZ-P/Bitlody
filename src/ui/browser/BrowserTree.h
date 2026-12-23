#pragma once
// The tree of the browser. Beyond TreeView it knows that a row is something to listen to: clicking a row that is
// already selected is reported as well (it stops the sound or plays it again), a device opens only with its arrow, the
// row that sounds shows moving bars instead of its icon, and what was typed in the search is highlighted.
#include "ui/controls/List.h"

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bitlody::ui::browser {

class BrowserTree final : public TreeView {
public:
    explicit BrowserTree(UiContext& context);

    // Rows that open and close wherever they are clicked. Other folders do so only at their arrow.
    std::function<bool(const TreeItem& item)> opensOnClick;
    std::function<bool(const TreeItem& item)> canLoad;              // what a double click and Enter are for
    std::function<void(int row, bool again)> onPressed;             // a plain click that did not open anything; again: the row was selected already
    std::function<void(const TreeItem& item, ListRow& row)> decorate;       // what changes from picture to picture: length, star
    std::function<bool(std::string_view key)> isSounding;
    std::function<float(std::string_view key)> aiGlow;              // 0..1
    std::function<std::string(int row)> hintOf;
    std::function<bool(const juce::KeyPress& key)> onKey;           // before the tree looks at it

    // Characters of the texts that were typed, by key. Empty when there is no search.
    void setMatches(std::unordered_map<std::string, std::vector<bool>> matches);

    int hoveredRow() const noexcept { return pointerY_ < 0.0f || !isHovered() ? -1 : rowAtY(pointerY_); }
    bool pickedForMenu() const noexcept { return forMenu_; }        // the last click was for the context menu
    void selectAll();
    void arrive(const std::vector<std::string>& keys);              // these rows are new: they assemble

    std::string hintText() override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    void rowPressed(int row, float x, juce::ModifierKeys mods) override;
    bool canActivate(int row) const override { return !canLoad || canLoad(itemAt(row)); }

private:
    void paintEntry(Canvas& c, const RowPaint& p) const;
    void drawBars(Canvas& c, RectF r, Color color) const;
    void drawText(Canvas& c, RectF r, const std::string& text, gfx::Font font, Color color, const std::vector<bool>* used) const;
    std::unordered_map<std::string, std::vector<bool>> matches_;
    std::vector<std::string> fresh_;
    Progress freshness_{0.32f};
    float pointerX_ = -1.0f, pointerY_ = -1.0f;
    bool again_ = false, forMenu_ = false;
};

}  // namespace bitlody::ui::browser
