#include "ui/controls/List.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr float kInset = 6.0f, kPad = 4.0f, kIndent = 16.0f;
constexpr double kTypingPause = 0.9;
constexpr int kMaxDepth = 64;

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

}  // namespace

ListView::ListView(UiContext& context) : Control(context) { addAndMakeVisible(bar_); }

// ------------------------------------------------------------------------------------- geometry
RectF ListView::rowArea(int row) const noexcept {
    // In double: a hundred thousand rows are millions of units long, where float only knows quarters.
    return {kInset, static_cast<float>(kPad + static_cast<double>(rowHeight) * row - scroll_.position()), std::max(0.0f, area().w - 2.0f * kInset), rowHeight};
}

int ListView::rowAtY(float y) const noexcept {
    const double at = (static_cast<double>(y) + scroll_.position() - kPad) / rowHeight;
    return at < 0.0 || at >= count_ ? -1 : static_cast<int>(at);
}

float ListView::caretX(int depth) const noexcept { return kInset + 6.0f + kIndent * static_cast<float>(depth); }

void ListView::updateExtent() { scroll_.setExtent(static_cast<double>(rowHeight) * count_ + 2.0 * kPad, getHeight()); }

void ListView::resized() {
    bar_.setBounds(getWidth() - ScrollBar::kThickness, 2, ScrollBar::kThickness, getHeight() - 4);
    updateExtent();
    requestFrame();
}

void ListView::reveal(int row, bool smooth) {
    if (row < 0 || row >= count_) return;
    updateExtent();
    const double top = kPad + static_cast<double>(rowHeight) * row;
    scroll_.reveal(top, top + rowHeight, kPad, smooth && !ui.reducedMotion);
    requestFrame();
}

// ------------------------------------------------------------------------------------ selection
void ListView::setRowCount(int count) {
    count_ = std::max(0, count);
    const auto gone = [this](int row) { return row >= count_; };
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(), gone), selection_.end());
    if (cursor_ >= count_) cursor_ = selection_.empty() ? -1 : selection_.back();
    if (anchor_ >= count_) anchor_ = cursor_;
    if (pressedRow_ >= count_) pressedRow_ = -1;
    snapGlows_ = true;
    updateExtent();
    requestFrame();
}

bool ListView::isSelected(int row) const noexcept { return std::binary_search(selection_.begin(), selection_.end(), row); }

void ListView::setSelection(std::vector<int> rows) {
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    rows.erase(std::remove_if(rows.begin(), rows.end(), [this](int r) { return r < 0 || r >= count_; }), rows.end());
    selection_ = std::move(rows);
    if (!isSelected(cursor_)) cursor_ = anchor_ = selection_.empty() ? -1 : selection_.back();
    requestFrame();
}

void ListView::setCurrent(int row, bool show) {
    cursor_ = anchor_ = row >= 0 && row < count_ ? row : -1;
    setSelection(cursor_ >= 0 ? std::vector<int>{cursor_} : std::vector<int>{});
    if (show) reveal(cursor_);
}

void ListView::changeSelection(std::vector<int> rows) {
    requestFrame();
    if (rows == selection_) return;
    selection_ = std::move(rows);
    fire(onSelect);
}

void ListView::rowsMoved(int from, int by) {
    // by < 0: the rows [from, from - by) are gone, and those behind them move up.
    const auto move = [&](int row) { return row < from ? row : row + by >= from ? row + by : -1; };
    std::vector<int> next;
    for (const int row : selection_)
        if (const int r = move(row); r >= 0) next.push_back(r);
    selection_ = std::move(next);
    cursor_ = cursor_ < 0 ? -1 : move(cursor_);
    anchor_ = anchor_ < 0 ? -1 : move(anchor_);
    snapGlows_ = true;
}

void ListView::pick(int row, juce::ModifierKeys mods) {
    if (multiSelect && mods.isShiftDown() && anchor_ >= 0) {
        cursor_ = row;
        std::vector<int> range;
        for (int i = std::min(anchor_, row); i <= std::max(anchor_, row); ++i)
            if (!ask(i).header) range.push_back(i);
        changeSelection(std::move(range));
        return;
    }
    cursor_ = anchor_ = row;
    if (multiSelect && mods.isCommandDown()) {
        std::vector<int> next = selection_;
        if (const auto at = std::lower_bound(next.begin(), next.end(), row); at != next.end() && *at == row) next.erase(at);
        else next.insert(at, row);
        changeSelection(std::move(next));
        return;
    }
    changeSelection({row});
}

int ListView::nextSelectable(int from, int direction) const {
    for (int i = from; i >= 0 && i < count_; i += direction)
        if (!ask(i).header) return i;
    return -1;
}

void ListView::moveTo(int row, bool extend, bool keepSelection) {
    if (count_ == 0) return;
    row = std::clamp(row, 0, count_ - 1);
    int next = nextSelectable(row, row >= cursor_ ? 1 : -1);
    if (next < 0) next = nextSelectable(row, row >= cursor_ ? -1 : 1);
    if (next < 0) return;
    reveal(next);
    if (keepSelection && multiSelect) {
        cursor_ = anchor_ = next;
        requestFrame();
        return;
    }
    pick(next, extend ? juce::ModifierKeys(juce::ModifierKeys::shiftModifier) : juce::ModifierKeys());
}

void ListView::tabbedInto() {
    if (cursor_ < 0) moveTo(0, false);
}

// ---------------------------------------------------------------------------------------- frames
void ListView::tick(double dt) {
    Control::tick(dt);
    if (typedFor_ > 0.0) {
        typedFor_ -= dt;
        if (typedFor_ <= 0.0) typed_.clear();
        requestFrame();
    }
    updateExtent();
    if (scroll_.step(dt)) {
        bar_.wake();
        requestFrame();
    }
    // Rows can move away from under the pointer.
    int over = isHovered() && isEnabled() ? rowAtY(pointerY_) : -1;
    if (over >= 0 && ask(over).header) over = -1;
    if (over != over_) {
        over_ = over;
        if (const auto tell = onHover) tell(over);
    }
    const int first = std::max(0, rowAtY(0.0f)), last = std::min(count_ - 1, first + static_cast<int>(area().h / rowHeight) + 2);
    for (int row = first; row <= last; ++row)
        if ((row == over_ || isSelected(row)) && std::none_of(glows_.begin(), glows_.end(), [row](const Glow& g) { return g.row == row; })) glows_.push_back({row});
    for (auto& g : glows_) {
        g.hover.set(g.row == over_ ? 1.0f : 0.0f);
        g.chosen.set(isSelected(g.row) ? 1.0f : 0.0f);
        if (snapGlows_) g.chosen.snap(g.chosen.target());
        animate(g.hover, dt);
        animate(g.chosen, dt);
    }
    snapGlows_ = false;
    glows_.erase(std::remove_if(glows_.begin(), glows_.end(), [&](const Glow& g) { return g.row < first || g.row > last || (!g.hover.moving() && !g.chosen.moving() && g.hover <= 0.0f && g.chosen <= 0.0f); }), glows_.end());
}

void ListView::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    if (sunken) c.box(area(), t.inset, t.controlRadius * 1.5f);
    if (count_ == 0) {
        const float y = area().cy();
        if (!emptyIcon.empty()) c.icon(emptyIcon, area().cx() - 12.0f, y - 26.0f, 24.0f, t.textFaint.fade(0.8f));
        if (!emptyText.empty()) {
            const float w = std::max(0.0f, area().w - 32.0f), h = c.textBlock(fonts::small, {0, 0, w, 0}, emptyText.in(ui), t.textFaint, true);
            const bool oneLine = h <= gfx::TextEngine::lineHeight(fonts::small) + 0.5f;
            if (oneLine) c.textIn(fonts::small, {16.0f, y + (emptyIcon.empty() ? -8.0f : 4.0f), w, 18.0f}, emptyText.in(ui), t.textFaint, Align::center);
            else c.textBlock(fonts::small, {16.0f, y + (emptyIcon.empty() ? -h / 2.0f : 6.0f), w, h}, emptyText.in(ui), t.textFaint);
        }
        return;
    }
    const gfx::ScopedClip clip(c, sunken ? area().inset(0.0f, 1.0f) : area());
    const int more = hiddenRows(), first = std::max(0, static_cast<int>((scroll_.position() - kPad) / rowHeight) - more), last = std::min(count_ - 1, first + 2 * more + static_cast<int>(area().h / rowHeight) + 2);
    for (int row = first; row <= last; ++row) {
        RowPaint p{row, rowArea(row), 0.0f, 0.0f, hasFocus()};
        p.area.y += shiftOf(row);
        if (p.area.bottom() < 0.0f || p.area.y > area().h) continue;
        if (const auto g = std::find_if(glows_.begin(), glows_.end(), [row](const Glow& x) { return x.row == row; }); g != glows_.end()) {
            p.hover = clamp01(g->hover);
            p.chosen = clamp01(g->chosen);
        }
        if (paintRow) paintRow(c, p);
        else drawRow(c, p, ask(row));
        if (row == rippleRow_) drawRipple(c, p.area, paint::radius(t, p.area.h), t.text.fade(0.55f));
        // The keyboard is on this row although it may not be selected.
        if (row == cursor_ && multiSelect && selection_.size() != 1) c.outline(p.area.inset(0.5f), t.accent.fade(0.8f * focusGlow()), paint::radius(t, p.area.h), 1.0f);
    }
    // Beside the round corners of the face, which must not be painted over.
    if (sunken) paint::fadeEdges(c, area().inset(kInset, 1.0f), t.inset, scroll_.position(), scroll_.limit() - scroll_.position());
    else if (edge) paint::fadeEdges(c, area(), edge->in(t), scroll_.position(), scroll_.limit() - scroll_.position());
}

void ListView::drawRow(Canvas& c, const RowPaint& p, const ListRow& row) const {
    const Theme& t = theme();
    const RectF q = p.area;
    if (row.header) {
        c.textIn(gfx::Font{gfx::Face::bold, 9.5f}, {q.x + 7.0f, q.y + 3.0f, q.w - 14.0f, q.h - 3.0f}, row.text, t.textFaint);
        return;
    }
    const float rad = paint::radius(t, q.h);
    if (p.hover > 0.01f && p.chosen < 0.99f) c.box(q, t.raised.withAlpha(0.35f * p.hover * (1.0f - p.chosen)), rad);
    if (p.chosen > 0.01f) {
        c.box(q, t.raised.mix(t.raisedHover, 0.5f * p.hover).withAlpha(0.8f * p.chosen), rad);
        // A small mark at the side while the list has the keyboard.
        if (p.focused) c.box({q.x, q.cy() - 5.0f * p.chosen, 2.5f, 10.0f * p.chosen}, t.accent, 1.25f);
    }
    float x = q.x + 6.0f + kIndent * static_cast<float>(row.depth);
    if (row.fold != ListRow::Fold::none) {
        c.icon(row.fold == ListRow::Fold::open ? "caret-down" : "caret-right", x, q.cy() - 5.0f, 10.0f, t.textFaint.mix(t.text, 0.7f * p.hover));
        x += 15.0f;
    } else {
        x += row.depth > 0 ? 3.0f : 2.0f;
    }
    const float dim = row.dim ? 0.5f : 1.0f;
    if (!row.icon.empty()) {
        c.icon(row.icon, x, q.cy() - 7.0f, 14.0f, (row.iconTint ? row.iconTint->in(t) : t.textDim).fade(dim));
        x += 21.0f;
    }
    float right = q.right() - 8.0f;
    if (!row.trailing.empty()) {
        const RectF at = trailingArea(q);
        const bool over = p.hover > 0.0f && at.contains(pointerX_, pointerY_);
        if (row.trailingOn || p.hover > 0.01f) c.iconIn(row.trailingOn ? row.trailing + ".fill" : row.trailing, at, over ? 13.0f : 11.0f, row.trailingOn ? t.accent.fade(over ? 1.0f : 0.8f) : t.textDim.mix(t.text, over ? 1.0f : 0.0f).fade(p.hover));
        right = at.x - 2.0f;
    }
    if (!row.detail.empty()) {
        const float w = std::min(c.measure(fonts::small, row.detail), (right - x) * 0.6f);
        c.textIn(fonts::small, {right - w, q.y, w + 0.5f, q.h}, row.detail, t.textFaint.mix(t.textDim, p.chosen).fade(dim), Align::right);
        right -= w + 8.0f;
    }
    const bool strong = row.strong || p.chosen > 0.5f;
    const gfx::ScopedVerbatim literal(c, row.verbatim);
    c.textIn(strong ? fonts::strong : fonts::body, {x, q.y, std::max(0.0f, right - x), q.h}, row.text, (row.fold != ListRow::Fold::none ? t.text : t.textDim.mix(t.text, std::max(p.chosen, row.strong ? 1.0f : 0.6f * p.hover))).fade(dim));
}

// ----------------------------------------------------------------------------------------- mouse
void ListView::mouseMove(const juce::MouseEvent& e) {
    pointerX_ = mouseX(e);
    pointerY_ = mouseY(e);
    requestFrame();
}

void ListView::mouseExit(const juce::MouseEvent& e) {
    pointerX_ = pointerY_ = -1.0f;
    Control::mouseExit(e);
}

void ListView::contextMenu(float x, float y) {
    const juce::Component::SafePointer<juce::Component> alive(this);
    enterFocus();
    if (alive == nullptr) return;
    int row = rowAtY(y);
    if (row >= 0 && ask(row).header) row = -1;
    if (row >= 0 && !isSelected(row)) pick(row, {});
    if (alive == nullptr) return;
    if (row >= count_) row = -1;                             // selecting it may have changed the list
    if (onRowMenu) fire(onRowMenu, row, x, y);
    else Control::contextMenu(x, y);
}

void ListView::mouseDown(const juce::MouseEvent& e) {
    pointerX_ = mouseX(e);
    pointerY_ = mouseY(e);
    pressedRow_ = -1;
    collapseOnRelease_ = asked_ = false;
    dragged_.reset();
    if (!acceptPress(e)) return;
    const juce::Component::SafePointer<juce::Component> alive(this);
    enterFocus();
    if (alive == nullptr) return;
    const int row = rowAtY(mouseY(e));
    const bool plain = !e.mods.isShiftDown() && !e.mods.isCommandDown();
    if (row < 0 || ask(row).header) {
        if (row < 0 && plain) {
            cursor_ = anchor_ = -1;
            changeSelection({});
        }
        return;
    }
    if (const auto content = ask(row); !content.trailing.empty() && onTrailing && trailingArea(rowArea(row)).contains(mouseX(e), mouseY(e))) {
        fire(onTrailing, row);
        return;
    }
    if (e.getNumberOfClicks() == 2 && plain) {
        if (canActivate(row)) fire(onActivate, row);
        return;
    }
    pressedRow_ = rippleRow_ = row;
    startRipple(mouseX(e), mouseY(e));
    if (plain && multiSelect && isSelected(row) && selection_.size() > 1) {
        // Perhaps all of them are about to be dragged. If not, this one is selected when the button comes up.
        collapseOnRelease_ = true;
        cursor_ = anchor_ = row;
        return;
    }
    pick(row, e.mods);
    if (alive != nullptr && row < count_) rowPressed(row, mouseX(e), e.mods);
}

void ListView::mouseDrag(const juce::MouseEvent& e) {
    if (pressedRow_ < 0 || !dragItem || ui.overlay == nullptr || !e.mouseWasDraggedSinceMouseDown()) return;
    if (!asked_) {
        asked_ = true;
        const auto make = dragItem;
        const juce::Component::SafePointer<juce::Component> alive(this);
        auto item = make(pressedRow_);
        if (alive == nullptr) return;
        dragged_ = std::move(item);
    }
    if (!dragged_) return;
    collapseOnRelease_ = false;
    ui.overlay->dragFrom(*this, e, [this] { return *dragged_; });
}

void ListView::mouseUp(const juce::MouseEvent&) {
    const int row = std::exchange(pressedRow_, -1);
    if (std::exchange(collapseOnRelease_, false) && row >= 0) pick(row, {});
    requestFrame();
}

void ListView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const float distance = wheelDistance(wheel.deltaY, wheel);
    if (!scroll_.canScroll() || distance == 0.0f || e.mods.isCtrlDown() || e.mods.isCommandDown()) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    scroll_.moveBy(-distance, !wheel.isSmooth && !ui.reducedMotion);
    bar_.wake();
}

// -------------------------------------------------------------------------------------- keyboard
bool ListView::keyPressed(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    const bool shift = mods.isShiftDown(), command = mods.isCommandDown();
    if (!isEnabled() || count_ == 0 || mods.isAltDown() || (mods.isCtrlDown() && !command)) return Control::keyPressed(key);
    const int page = std::max(1, static_cast<int>(area().h / rowHeight) - 1);
    if (key.isKeyCode(juce::KeyPress::downKey)) moveTo(cursor_ + 1, shift, command);
    else if (key.isKeyCode(juce::KeyPress::upKey)) moveTo(cursor_ < 0 ? count_ - 1 : cursor_ - 1, shift, command);
    else if (key.isKeyCode(juce::KeyPress::pageDownKey)) moveTo(cursor_ + page, shift, command);
    else if (key.isKeyCode(juce::KeyPress::pageUpKey)) moveTo(cursor_ - page, shift, command);
    else if (key.isKeyCode(juce::KeyPress::homeKey)) moveTo(0, shift, command);
    else if (key.isKeyCode(juce::KeyPress::endKey)) moveTo(count_ - 1, shift, command);
    else if (key.isKeyCode(juce::KeyPress::returnKey) && cursor_ >= 0 && !command) {
        if (canActivate(cursor_)) fire(onActivate, cursor_);
        else rowPressed(cursor_, 0.0f, {});
    } else if (command && multiSelect && key.isKeyCode(juce::KeyPress::spaceKey) && cursor_ >= 0) {
        pick(cursor_, mods);
    } else if (command && multiSelect && juce::CharacterFunctions::toLowerCase(static_cast<juce::juce_wchar>(key.getKeyCode())) == 'a') {
        std::vector<int> all;
        for (int i = 0; i < count_; ++i)
            if (!ask(i).header) all.push_back(i);
        changeSelection(std::move(all));
    } else if (command || !typeToFind) {
        return Control::keyPressed(key);
    } else {
        auto c = key.getTextCharacter();
        if (c == 0 && key.getKeyCode() > 32 && key.getKeyCode() < 127) c = juce::CharacterFunctions::toLowerCase(static_cast<juce::juce_wchar>(key.getKeyCode()));
        return find(c) || Control::keyPressed(key);
    }
    return true;
}

// Jumps to the next row that begins with what was typed. A space alone belongs to the transport.
bool ListView::find(juce::juce_wchar character) {
    if (character < 32 || character == 127 || (character == ' ' && typed_.isEmpty()) || (character >= 0xE000 && character < 0xF900)) return false;
    typed_ += juce::String::charToString(character);
    typedFor_ = kTypingPause;
    requestFrame();
    // The same letter again and again goes through all rows that begin with it.
    const bool same = typed_.length() > 1 && typed_.containsOnly(typed_.substring(0, 1));
    const juce::String wanted = same ? typed_.substring(0, 1) : typed_;
    const int start = std::max(0, cursor_ + (typed_.length() == 1 || same ? 1 : 0));
    for (int i = 0; i < count_; ++i) {
        const int row = (start + i) % count_;
        const ListRow content = ask(row);
        if (content.header || !toJuce(content.text).startsWithIgnoreCase(wanted)) continue;
        if (row != cursor_ || !isSelected(row)) {
            reveal(row);
            pick(row, {});
        }
        return true;
    }
    return true;
}

// ------------------------------------------------------------------------------------------ tree
TreeView::TreeView(UiContext& context) : ListView(context) {
    rowAt = [this](int row) {
        const Row& r = rows_[static_cast<std::size_t>(row)];
        ListRow out = r.item.row;
        out.depth = r.depth;
        out.fold = !r.item.folder ? ListRow::Fold::none : isOpen(r.item.key) ? ListRow::Fold::open : ListRow::Fold::closed;
        return out;
    };
}

void TreeView::append(const std::string& folder, int depth, std::vector<Row>& out) const {
    if (!childrenOf || depth > kMaxDepth) return;
    for (auto& item : childrenOf(folder)) {
        const bool open = item.folder && isOpen(item.key);
        const std::string key = item.key;
        out.push_back({std::move(item), depth});
        if (open) append(key, depth + 1, out);
    }
}

void TreeView::reload() {
    const auto selected = selectedKeys();
    const std::string at = current() >= 0 && current() < static_cast<int>(rows_.size()) ? itemAt(current()).key : std::string();
    rows_.clear();
    append({}, 0, rows_);
    fold_.finish();
    std::vector<int> next;
    for (const auto& key : selected)
        if (const int row = rowOf(key); row >= 0) next.push_back(row);
    setSelection({});
    setRowCount(static_cast<int>(rows_.size()));
    if (const int row = rowOf(at); row >= 0 && std::find(next.begin(), next.end(), row) != next.end()) setCurrent(row, false);
    setSelection(std::move(next));
}

int TreeView::rowOf(const std::string& key) const noexcept {
    if (key.empty()) return -1;
    const auto at = std::find_if(rows_.begin(), rows_.end(), [&](const Row& r) { return r.item.key == key; });
    return at == rows_.end() ? -1 : static_cast<int>(at - rows_.begin());
}

void TreeView::setOpen(const std::string& key, bool open, bool animated) {
    if (open == isOpen(key)) return;
    if (open) open_.insert(key);
    else open_.erase(key);
    const int row = rowOf(key);
    if (row < 0 || !itemAt(row).folder) return;
    const auto first = rows_.begin() + row + 1;
    const int depth = rows_[static_cast<std::size_t>(row)].depth;
    int moved = 0;
    if (open) {
        std::vector<Row> inside;
        append(key, depth + 1, inside);
        moved = static_cast<int>(inside.size());
        rows_.insert(first, std::make_move_iterator(inside.begin()), std::make_move_iterator(inside.end()));
        rowsMoved(row + 1, moved);
    } else {
        const auto last = std::find_if(first, rows_.end(), [depth](const Row& r) { return r.depth <= depth; });
        moved = static_cast<int>(last - first);
        const bool inside = current() > row && current() <= row + moved;
        rows_.erase(first, last);
        rowsMoved(row + 1, -moved);
        if (inside) setCurrent(row, false);                  // the keyboard stays on the folder
    }
    setRowCount(static_cast<int>(rows_.size()));
    foldRow_ = row;
    foldCount_ = moved;
    opening_ = open;
    if (animated && !ui.reducedMotion && moved > 0) fold_.restart();
    else fold_.finish();
    requestFrame();
}

void TreeView::toggle(int row) {
    const std::string key = itemAt(row).key;                 // a copy: the rows are about to move
    setOpen(key, !isOpen(key));
}

std::vector<std::string> TreeView::openFolders() const {
    std::vector<std::string> keys(open_.begin(), open_.end());
    std::sort(keys.begin(), keys.end());
    return keys;
}

void TreeView::setOpenFolders(const std::vector<std::string>& keys) {
    open_ = {keys.begin(), keys.end()};
    reload();
}

std::vector<std::string> TreeView::selectedKeys() const {
    std::vector<std::string> keys;
    for (const int row : selection())
        if (row < static_cast<int>(rows_.size())) keys.push_back(itemAt(row).key);
    return keys;
}

void TreeView::setCurrentKey(const std::string& key, bool show) { setCurrent(rowOf(key), show); }

void TreeView::tick(double dt) {
    animate(fold_, dt);
    ListView::tick(dt);
}

int TreeView::hiddenRows() const { return fold_.done() ? 0 : std::min(foldCount_, static_cast<int>(area().h / rowHeight) + 1); }

// Rows below an opening folder begin where they were and slide to their new place; the other way round when it closes.
float TreeView::shiftOf(int row) const {
    if (fold_.done() || row <= foldRow_) return 0.0f;
    const float way = std::min(rowHeight * static_cast<float>(foldCount_), area().h) * (1.0f - fold_.easeOut());
    if (!opening_) return way;
    // The rows of the folder come out from under it.
    const float natural = rowArea(row).y - rowArea(foldRow_).y - rowHeight;
    return row > foldRow_ + foldCount_ ? -way : -std::min(way, natural);
}

void TreeView::rowPressed(int row, float x, juce::ModifierKeys mods) {
    const Row& r = rows_[static_cast<std::size_t>(row)];
    if (!r.item.folder) return;
    const bool onCaret = x >= caretX(r.depth) - 4.0f && x < caretX(r.depth) + 15.0f;
    if (onCaret || (!mods.isShiftDown() && !mods.isCommandDown())) toggle(row);
}

bool TreeView::keyPressed(const juce::KeyPress& key) {
    const int row = current();
    if (row >= 0 && row < rowCount() && !key.getModifiers().isAnyModifierKeyDown()) {
        const Row& r = rows_[static_cast<std::size_t>(row)];
        if (key.isKeyCode(juce::KeyPress::rightKey)) {
            if (r.item.folder && !isOpen(r.item.key)) toggle(row);
            else if (r.item.folder && row + 1 < rowCount() && rows_[static_cast<std::size_t>(row + 1)].depth > r.depth) moveTo(row + 1, false);
            return true;
        }
        if (key.isKeyCode(juce::KeyPress::leftKey)) {
            if (r.item.folder && isOpen(r.item.key)) {
                toggle(row);
                return true;
            }
            int parent = row - 1;
            while (parent >= 0 && rows_[static_cast<std::size_t>(parent)].depth >= r.depth) --parent;
            if (parent >= 0) moveTo(parent, false);
            return true;
        }
    }
    return ListView::keyPressed(key);
}

}  // namespace bitlody::ui
