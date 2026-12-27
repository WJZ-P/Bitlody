#include "ui/browser/BrowserTree.h"

#include "ui/browser/Entry.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace bitlody::ui::browser {

namespace fonts = gfx::fonts;

namespace {

constexpr float kIndent = 16.0f, kIcon = 14.0f, kStar = 24.0f;
constexpr gfx::Font kHeading{gfx::Face::bold, 9.5f};

}  // namespace

BrowserTree::BrowserTree(UiContext& context) : TreeView(context) {
    typeToFind = false;                     // single letters are shortcuts, and searching has its own field
    edge = &Theme::panel;
    paintRow = [this](Canvas& c, const RowPaint& p) { paintEntry(c, p); };
    const auto plain = rowAt;
    rowAt = [this, plain](int i) {
        ListRow row = plain(i);
        if (row.fold == ListRow::Fold::open && row.icon == "folder.fill") row.icon = "folder-open.fill";
        if (decorate && !row.header) decorate(itemAt(i), row);
        return row;
    };
}

void BrowserTree::setMatches(std::unordered_map<std::string, std::vector<bool>> matches) {
    matches_ = std::move(matches);
    requestFrame();
}

void BrowserTree::selectAll() {
    std::vector<int> all;
    for (int i = 0; i < rowCount(); ++i)
        if (!itemAt(i).row.header && !itemAt(i).folder) all.push_back(i);
    setSelection(std::move(all));
    fire(onSelect);
}

void BrowserTree::arrive(const std::vector<std::string>& keys) {
    if (keys.empty() || ui.reducedMotion) return;
    fresh_ = keys;
    std::sort(fresh_.begin(), fresh_.end());
    freshness_.restart();
    requestFrame();
}

void BrowserTree::tick(double dt) {
    animate(freshness_, dt);
    if (freshness_.done()) fresh_.clear();
    TreeView::tick(dt);
}

std::string BrowserTree::hintText() {
    const int row = hoveredRow();
    return row >= 0 && row < rowCount() && hintOf ? hintOf(row) : std::string();
}

// ------------------------------------------------------------------------------------------- input
void BrowserTree::mouseMove(const juce::MouseEvent& e) {
    pointerX_ = mouseX(e);
    pointerY_ = mouseY(e);
    TreeView::mouseMove(e);
}

void BrowserTree::mouseExit(const juce::MouseEvent& e) {
    pointerX_ = pointerY_ = -1.0f;
    TreeView::mouseExit(e);
}

void BrowserTree::mouseDown(const juce::MouseEvent& e) {
    pointerX_ = mouseX(e);
    pointerY_ = mouseY(e);
    const int row = rowAtY(mouseY(e));
    again_ = row >= 0 && selection().size() == 1 && selection().front() == row;
    forMenu_ = e.mods.isPopupMenu();
    TreeView::mouseDown(e);
}

void BrowserTree::rowPressed(int row, float x, juce::ModifierKeys mods) {
    const bool again = std::exchange(again_, false);
    const TreeItem& item = itemAt(row);
    if (mods.isShiftDown() || mods.isCommandDown()) return;
    if (item.folder) {
        const float caret = caretX(rowAt(row).depth);
        if (!opensOnClick || opensOnClick(item) || (x >= caret - 5.0f && x < caret + 15.0f)) {
            const std::string key = item.key;               // a copy: the rows are about to move
            setOpen(key, !isOpen(key));
            return;
        }
    }
    fire(onPressed, row, again);
}

bool BrowserTree::keyPressed(const juce::KeyPress& key) {
    forMenu_ = false;
    if (onKey && onKey(key)) return true;
    return TreeView::keyPressed(key);
}

// ---------------------------------------------------------------------------------------- pictures
// Four bars that go up and down while something plays.
void BrowserTree::drawBars(Canvas& c, RectF r, Color color) const {
    static constexpr float kSpeed[] = {7.3f, 9.1f, 6.1f, 8.2f};
    c.setSnap(false);
    for (int i = 0; i < 4; ++i) {
        const auto wave = static_cast<float>(std::sin(std::fmod(c.time * kSpeed[i] + i * 1.7, 2.0 * std::numbers::pi)));
        const float h = ui.reducedMotion ? 5.0f + static_cast<float>(i % 2) * 4.0f : 6.5f + 4.0f * wave;
        c.box({r.x + 1.0f + 3.2f * static_cast<float>(i), r.bottom() - 1.5f - h, 2.2f, h}, color, 0.8f);
    }
    c.setSnap(true);
}

void BrowserTree::drawText(Canvas& c, RectF r, const std::string& text, gfx::Font font, Color color, const std::vector<bool>* used) const {
    if (used == nullptr || used->empty() || r.w <= 0.0f) {
        c.textIn(font, r, text, color);
        return;
    }
    // Piece by piece, in turns with and without what was typed. The marks stay in place when the text is shortened,
    // because it only loses its end.
    const std::string shown = ui.gfx.text.elide(font, text, r.w, c.verbatim());
    const float baseline = r.cy() + gfx::TextEngine::capHeight(font) / 2.0f;
    float x = r.x;
    std::size_t from = 0, i = 0, n = 0;
    bool lit = used->front();
    const auto flush = [&](std::size_t to) {
        if (to > from) x += c.text(font, x, baseline, std::string_view(shown).substr(from, to - from), lit ? theme().accent : color);
        from = to;
    };
    while (i < shown.size()) {
        const std::size_t start = i;
        gfx::nextCodepoint(shown, i);
        if (const bool now = n < used->size() && (*used)[n]; now != lit) {
            flush(start);
            lit = now;
        }
        ++n;
    }
    flush(shown.size());
}

void BrowserTree::paintEntry(Canvas& c, const RowPaint& p) const {
    const Theme& t = theme();
    const TreeItem& item = itemAt(p.row);
    const ListRow row = rowAt(p.row);
    const RectF q = p.area;
    const float left = q.x + 6.0f + kIndent * static_cast<float>(row.depth);
    // While a folder opens, its rows wait on top of each other below it. They appear as they part.
    const float above = p.row > 0 ? rowArea(p.row - 1).y + shiftOf(p.row - 1) : q.y - rowHeight;
    const gfx::ScopedAlpha appear(c, std::clamp((q.y - above) / rowHeight, 0.0f, 1.0f));
    if (row.header) {
        c.textIn(kHeading, {left + (row.depth > 0 ? 3.0f : 1.0f), q.y + 3.0f, q.right() - left - 8.0f, q.h - 3.0f}, row.text, t.textFaint);
        return;
    }
    const bool fresh = !fresh_.empty() && std::binary_search(fresh_.begin(), fresh_.end(), item.key);
    if (fresh) c.setDissolve(1.0f - freshness_.easeOut());

    // ---- The row itself
    const float radius = paint::radius(t, q.h);
    if (const float glow = aiGlow ? aiGlow(item.key) : 0.0f; glow > 0.0f) c.box(q, t.ai.withAlpha(0.28f * glow), radius);
    if (p.hover > 0.01f && p.chosen < 0.99f) c.box(q, t.raised.withAlpha(0.35f * p.hover * (1.0f - p.chosen)), radius);
    if (p.chosen > 0.01f) {
        c.box(q, t.raised.mix(t.raisedHover, 0.5f * p.hover).withAlpha(0.8f * p.chosen), radius);
        if (p.focused) c.box({q.x, q.cy() - 5.0f * p.chosen, 2.5f, 10.0f * p.chosen}, t.accent, 1.25f);     // the keyboard is here
    }

    // ---- From the left: arrow, icon
    float x = left;
    const bool folds = row.fold != ListRow::Fold::none;
    if (folds) {
        c.icon(row.fold == ListRow::Fold::open ? "caret-down" : "caret-right", x, q.cy() - 5.0f, 10.0f, t.textFaint.mix(t.text, 0.7f * p.hover));
        x += 15.0f;
    } else {
        x += row.depth > 0 ? 3.0f : 2.0f;
    }
    const float dim = row.dim ? 0.5f : 1.0f;
    const Color tint = (row.iconTint ? row.iconTint->in(t) : t.textDim).fade(dim);
    if (isSounding && isSounding(item.key)) {
        drawBars(c, {x, q.cy() - 7.0f, kIcon, kIcon}, t.accent);
        x += 21.0f;
    } else if (!row.icon.empty()) {
        c.icon(row.icon, x, q.cy() - 7.0f, kIcon, tint);
        x += 21.0f;
    }

    // ---- From the right: star, details
    float right = q.right() - 8.0f;
    if (!row.trailing.empty() && (row.trailingOn || p.hover > 0.01f)) {
        const RectF star{q.right() - kStar, q.y, kStar, q.h};
        const bool over = p.hover > 0.0f && star.contains(pointerX_, pointerY_);
        c.iconIn(row.trailingOn ? row.trailing + ".fill" : row.trailing, star, over ? 13.0f : 11.0f, row.trailingOn ? t.accent.fade(over ? 1.0f : 0.8f) : t.textDim.mix(t.text, over ? 1.0f : 0.0f).fade(p.hover));
        right = star.x - 2.0f;
    }
    if (!row.detail.empty()) {
        // How much is in a folder matters only while somebody looks at it.
        const float shown = item.folder && !row.strong ? std::max(p.hover, p.chosen) : 1.0f;
        if (shown > 0.01f) {
            const float w = std::min(c.measure(fonts::small, row.detail), (right - x) * 0.45f);
            c.textIn(fonts::small, {right - w, q.y, w + 0.5f, q.h}, row.detail, t.textFaint.mix(t.textDim, p.chosen).fade(dim * shown), Align::right);
            right -= w + 8.0f;
        }
    }

    // ---- The name
    const bool strong = row.strong || p.chosen > 0.5f;
    const Color ink = folds && row.depth == 0 ? t.text : t.textDim.mix(t.text, std::max(p.chosen, row.strong ? 1.0f : 0.6f * p.hover));
    const auto match = matches_.find(item.key);
    const auto kind = Entry::kindOf(item.key);
    const gfx::ScopedVerbatim literal(c, kind == Entry::Kind::file || kind == Entry::Kind::folder || kind == Entry::Kind::plugin ||
                                         kind == Entry::Kind::media || kind == Entry::Kind::clip);
    drawText(c, {x, q.y, std::max(0.0f, right - x), q.h}, row.text, strong ? fonts::strong : fonts::body, ink.fade(dim), match != matches_.end() ? &match->second : nullptr);
    if (fresh) c.setDissolve(0.0f);
}

}  // namespace bitlody::ui::browser
