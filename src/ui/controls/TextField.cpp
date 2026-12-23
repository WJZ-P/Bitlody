#include "ui/controls/TextField.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

#if JUCE_MAC
constexpr bool kMac = true;
#else
constexpr bool kMac = false;
#endif

constexpr int kBlinkMs = 530, kBlinks = 24;              // after about 13 s without a key the caret stays on and the program sleeps
constexpr char32_t kDot = 0x2022;                        // what the outside sees of a password

// Punctuation that must not begin a row.
bool closes(char32_t c) noexcept {
    switch (c) {
        case 0x3001: case 0x3002: case 0xFF0C: case 0xFF01: case 0xFF1F: case 0xFF1A: case 0xFF1B: case 0xFF09: case 0x300D: case 0x300F: case 0x300B: case 0x201D: case 0x2026: return true;
        default: return false;
    }
}

juce::Rectangle<int> enclosing(RectF r) noexcept {
    const int x = static_cast<int>(std::floor(r.x)), y = static_cast<int>(std::floor(r.y));
    return {x, y, std::max(1, static_cast<int>(std::ceil(r.right())) - x), static_cast<int>(std::ceil(r.bottom())) - y};
}

}  // namespace

Clipboard& clipboard() {
    static Clipboard system{[](const std::string& text) { juce::SystemClipboard::copyTextToClipboard(toJuce(text)); }, [] { return fromJuce(juce::SystemClipboard::getTextFromClipboard()); }};
    return system;
}

// ------------------------------------------------------------------------------------- text box
TextBox::TextBox(UiContext& context, Caption hintText, bool wraps) : Control(context), placeholder(std::move(hintText)), wraps_(wraps) {
    setMouseCursor(juce::MouseCursor::IBeamCursor);
}

TextBox::~TextBox() {
    blink_.stopTimer();
    // Otherwise the system could still send text here.
    if (hasKeyboardFocus(false))
        if (auto* peer = getPeer()) peer->closeInputMethodContext();
}

std::string TextBox::text() const {
    if (!isComposing()) return toUtf8(buffer_.text());
    return toUtf8(buffer_.slice(0, composing_.front().first)) + toUtf8(buffer_.slice(composing_.back().second, buffer_.size()));
}

void TextBox::setText(const std::string& utf8) {
    const bool typing = isComposing() || (hasFocus() && text() != original_);
    original_ = utf8;
    if (typing || text() == utf8) return;
    composing_.clear();
    freshFrom_ = freshTo_ = -1;
    buffer_.reset(toUtf32(utf8));
    reported_ = utf8;
    rowEnd_ = false;
    textChanged();
    if (!hasFocus()) scroll_.moveTo(0.0, false);         // unattended text shows its beginning
}

void TextBox::replaceAll(const std::string& utf8) {
    stopComposing();
    if (!settle()) return;
    buffer_.replace(0, buffer_.size(), cleaned(toUtf32(utf8)));
    textChanged();
    settle();
}

void TextBox::startTyping(bool selectEverything) {
    const juce::Component::SafePointer<juce::Component> alive(this);
    enterFocus();
    if (alive == nullptr) return;
    if (selectEverything) selectAll();
    else caretMoved();                                   // it may be out of sight
}

void TextBox::select(int from, int to) {
    buffer_.select(from, to);
    rowEnd_ = false;
    goalX_.reset();
    caretMoved();
}

void TextBox::setReadOnly(bool readOnly) {
    if (readOnly_ == readOnly) return;
    readOnly_ = readOnly;
    if (hasKeyboardFocus(false))
        if (auto* peer = getPeer()) peer->refreshTextInputTarget();
    requestFrame();
}

void TextBox::setPassword(bool password) {
    if (password_ == password) return;
    password_ = password;
    textChanged();
}

void TextBox::setInvalid(bool invalid) {
    if (invalid_ == invalid) return;
    invalid_ = invalid;
    requestFrame();
}

// ------------------------------------------------------------------------------------------ rows
float TextBox::advance(char32_t c) const { return password_ ? font.size * 0.62f : ui.gfx.text.advance(font, static_cast<std::uint32_t>(c)); }

const std::vector<TextBox::Row>& TextBox::rows() const {
    breakRows();
    return rows_;
}

// The same rules as TextEngine::wrap(), but it also says where every character is.
void TextBox::breakRows() const {
    const float width = wraps_ ? std::max(20.0f, textArea().w) : 0.0f;
    if (!stale_ && brokenAt_ == width) return;
    stale_ = false;
    brokenAt_ = width;
    rows_.clear();
    const auto& text = buffer_.text();
    const int n = buffer_.size();
    x_.assign(text.size(), 0.0f);
    int start = 0, breakAt = -1;
    float x = 0.0f, xAtBreak = 0.0f;
    const auto emit = [&](int end, float w, bool soft) {
        rows_.push_back({start, end, w, soft, password_ ? std::string() : toUtf8(buffer_.slice(start, end))});
    };
    for (int i = 0; i < n; ++i) {
        const auto at = static_cast<std::size_t>(i);
        const char32_t c = text[at];
        if (c == U'\n') {
            x_[at] = x;
            emit(i, x, false);
            start = i + 1;
            x = 0.0f;
            breakAt = -1;
            continue;
        }
        const float w = advance(c);
        if (wraps_ && isCjk(c) && !closes(c) && i > start) {
            breakAt = i;
            xAtBreak = x;
        }
        if (wraps_ && x + w > width && i > start && c != U' ') {
            const bool atBreak = breakAt > start;
            const int end = atBreak ? breakAt : i;
            const float used = atBreak ? xAtBreak : x;
            emit(end, used, true);
            for (int k = end; k < i; ++k) x_[static_cast<std::size_t>(k)] -= used;
            x -= used;
            start = end;
            breakAt = -1;
        }
        x_[at] = x;
        x += w;
        if (wraps_ && (c == U' ' || c == U'-' || c == U'/')) {
            breakAt = i + 1;
            xAtBreak = x;
        }
    }
    emit(n, x, false);
}

int TextBox::rowOf(int index, bool rowEnd) const {
    const auto& all = rows();
    const auto after = std::upper_bound(all.begin(), all.end(), index, [](int i, const Row& r) { return i < r.from; });
    const int row = std::max(0, static_cast<int>(after - all.begin()) - 1);
    return rowEnd && row > 0 && all[static_cast<std::size_t>(row)].from == index && all[static_cast<std::size_t>(row - 1)].soft ? row - 1 : row;
}

float TextBox::xOf(int index, int row) const {
    const Row& r = rows()[static_cast<std::size_t>(row)];
    return index >= r.to ? r.width : x_[static_cast<std::size_t>(std::max(index, r.from))];
}

float TextBox::offsetX() const {
    if (wraps_ || align_ == Align::left) return 0.0f;
    const float spare = std::max(0.0f, textArea().w - rows().front().width - 2.0f);
    return align_ == Align::center ? spare / 2.0f : spare;
}

// Relative to the first row, before scrolling.
RectF TextBox::caretArea(int index, bool rowEnd) const {
    const int row = rowOf(index, rowEnd);
    const float h = std::min(rowHeight(), font.size + 4.0f);
    return {offsetX() + xOf(index, row), rowHeight() * static_cast<float>(row) + (rowHeight() - h) / 2.0f, 1.5f, h};
}

TextBox::Place TextBox::placeAt(float x, float y) const {
    const RectF a = textArea();
    const auto& all = rows();
    const float px = x - a.x - offsetX() + (wraps_ ? 0.0f : static_cast<float>(scroll_.position())), py = y - a.y + static_cast<float>(scroll_.position());
    const int row = wraps_ ? std::clamp(static_cast<int>(std::floor(py / rowHeight())), 0, static_cast<int>(all.size()) - 1) : 0;
    const Row& r = all[static_cast<std::size_t>(row)];
    for (int i = r.from; i < r.to;) {
        const int next = std::min(buffer_.next(i), r.to);
        if (px < (xOf(i, row) + xOf(next, row)) / 2.0f) return {i, false};
        i = next;
    }
    return {r.to, r.soft};
}

// ----------------------------------------------------------------------------------- after changes
void TextBox::textChanged() {
    stale_ = true;
    goalX_.reset();
    caretMoved();
}

void TextBox::caretMoved() {
    requestFrame();
    wakeCaret();
    const RectF a = textArea();
    if (a.w <= 0.0f || a.h <= 0.0f) return;
    const RectF at = caretArea(buffer_.caret(), rowEnd_);
    if (wraps_) {
        scroll_.setExtent(rowHeight() * static_cast<float>(rows().size()), a.h);
        scroll_.reveal(at.y, at.bottom(), 1.0, !ui.reducedMotion && caretPlaced_);
    } else {
        scroll_.setExtent(rows().front().width + 2.0f, a.w);
        scroll_.reveal(at.x, at.right(), std::min(20.0f, a.w * 0.2f), false);
    }
}

void TextBox::wakeCaret() {
    if (hasFocus() && !hadFocus_) {
        hadFocus_ = true;
        caretPlaced_ = false;                            // appears where it is instead of gliding there
    }
    blink_.on = true;
    blink_.left = kBlinks;
    if (hasFocus() && getPeer() != nullptr && !ui.reducedMotion) blink_.startTimer(kBlinkMs);
}

void TextBox::Blink::timerCallback() {
    on = box.hasFocus() && --left > 0 ? !on : true;
    if (!box.hasFocus() || left <= 0) stopTimer();
    box.requestFrame();
}

std::u32string TextBox::cleaned(std::u32string_view in) const {
    std::u32string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        char32_t c = in[i];
        if (c == U'\r') {
            if (i + 1 < in.size() && in[i + 1] == U'\n') continue;
            c = U'\n';
        }
        if (c == U'\n' && !wraps_) c = U' ';
        if (c == U'\t') c = U' ';
        if (c != U'\n' && (c < 32 || c == 127)) continue;
        if (accepts && !accepts(c)) continue;
        out.push_back(c);
    }
    return out;
}

// Input methods must see their text exactly as they sent it, or their positions would be wrong. So it is
// checked when they are done with it.
bool TextBox::settle() {
    if (isComposing()) return true;
    if (freshFrom_ >= 0) {
        const int from = std::exchange(freshFrom_, -1), to = std::exchange(freshTo_, -1);
        std::u32string good = cleaned(buffer_.slice(from, to));
        if (const int over = buffer_.size() - (to - from) + static_cast<int>(good.size()) - maxLength; maxLength > 0 && over > 0) good.resize(static_cast<std::size_t>(std::max(0, static_cast<int>(good.size()) - over)));
        if (good != buffer_.slice(from, to)) {
            buffer_.openComposition();                   // keeps it in the same undo step
            buffer_.replace(from, to, good);
            buffer_.closeComposition();
            textChanged();
        }
    }
    std::string now = text();
    if (now == reported_) return true;
    reported_ = now;
    return fire(onChange, now);
}

bool TextBox::commit(bool always) {
    if (!settle()) return false;
    const std::string now = text();
    if (!always && now == original_) return true;
    original_ = now;
    return fire(onCommit, now);
}

void TextBox::stopComposing() {
    if (hasKeyboardFocus(false))
        if (auto* peer = getPeer()) peer->closeInputMethodContext();     // on Windows this may still deliver the text
    composing_.clear();
    buffer_.closeComposition();
}

// The keyboard has gone elsewhere, or is about to.
void TextBox::leave() {
    composing_.clear();
    buffer_.closeComposition();
    blink_.stopTimer();
    hadFocus_ = false;
    if (menuOpen_) return;                               // the context menu of this box has it; it comes back
    if (commitsOnLeave) commit(false);
    else settle();
}

void TextBox::finishEditing() {
    const juce::Component::SafePointer<juce::Component> alive(this);
    menuOpen_ = false;
    leave();
    if (alive != nullptr) leaveFocus();
}

void TextBox::focusGained(FocusChangeType cause) {
    Control::focusGained(cause);
    wakeCaret();
}

void TextBox::focusLost(FocusChangeType cause) {
    Control::focusLost(cause);
    leave();
}

void TextBox::resized() { caretMoved(); }

void TextBox::tick(double dt) {
    Control::tick(dt);
    if (menuOpen_ && (ui.overlay == nullptr || !ui.overlay->isOpenFor(*this))) {
        menuOpen_ = false;
        if (!hasFocus()) hadFocus_ = true;
    }
    // Without a window (tests, AIs) nobody calls focusLost().
    if (!hasFocus() && hadFocus_) later([this] { if (!hasFocus()) leave(); });
    if (hasFocus() != hadFocus_) {
        hadFocus_ = hasFocus();
        requestFrame();
    }
    if (dragUnit_ > 0) {
        // Dragging the selection past an edge scrolls, faster with distance.
        const RectF a = textArea();
        const float beyond = wraps_ ? (dragY_ < a.y ? dragY_ - a.y : std::max(0.0f, dragY_ - a.bottom())) : (dragX_ < a.x ? dragX_ - a.x : std::max(0.0f, dragX_ - a.right()));
        if (beyond != 0.0f && scroll_.canScroll()) {
            scroll_.moveBy(std::clamp(beyond, -60.0f, 60.0f) * 9.0 * dt, false);
            extendTo(dragX_, dragY_);
            requestFrame();
        }
    }
    if (scroll_.step(dt)) requestFrame();
    const RectF at = caretArea(buffer_.caret(), rowEnd_);
    if (!caretPlaced_ || at.y != caretY_.target()) {
        caretX_.snap(at.x);
        caretY_.snap(at.y);
        caretPlaced_ = true;
    }
    caretX_.set(at.x);
    animate(caretX_, dt);
    wrong_.set(invalid_ ? 1.0f : 0.0f);
    animate(wrong_, dt);
}

// --------------------------------------------------------------------------------- input methods
void TextBox::setHighlightedRegion(const juce::Range<int>& range) {
    buffer_.select(range.getStart(), range.getEnd());
    rowEnd_ = false;
    goalX_.reset();
    caretMoved();
}

void TextBox::insertTextAtCaret(const juce::String& text) {
    if (!isTextInputActive()) return;
    if (freshFrom_ >= 0 && !isComposing() && !settle()) return;
    const std::u32string in = toUtf32(fromJuce(text));
    const int from = buffer_.from();
    buffer_.replace(from, buffer_.to(), in, EditBuffer::Kind::typing);
    freshFrom_ = from;
    freshTo_ = from + static_cast<int>(in.size());
    rowEnd_ = false;
    textChanged();
    // The system goes on using this object after the call, and the owner may delete it: tell the owner afterwards.
    if (getPeer() != nullptr) later([this] { settle(); });
    else settle();
}

void TextBox::setTemporaryUnderlining(const juce::Array<juce::Range<int>>& regions) {
    composing_.clear();
    for (const auto& r : regions)
        if (!r.isEmpty()) composing_.emplace_back(r.getStart(), r.getEnd());
    if (isComposing()) buffer_.openComposition();
    else buffer_.closeComposition();
    requestFrame();
    if (getPeer() != nullptr) later([this] { settle(); });
    else settle();
}

juce::String TextBox::getTextInRange(const juce::Range<int>& range) const {
    const auto part = buffer_.slice(range.getStart(), range.getEnd());
    return toJuce(toUtf8(password_ ? std::u32string(part.size(), kDot) : std::u32string(part)));
}

juce::Rectangle<int> TextBox::getCaretRectangleForCharIndex(int index) const {
    const RectF a = textArea();
    RectF at = caretArea(std::clamp(index, 0, buffer_.size()), index == buffer_.caret() && rowEnd_);
    at.x += a.x - (wraps_ ? 0.0f : static_cast<float>(scroll_.position()));
    at.y += wraps_ ? a.y - static_cast<float>(scroll_.position()) : a.y + (a.h - rowHeight()) / 2.0f;
    return enclosing(at);
}

int TextBox::getCharIndexForPoint(juce::Point<int> point) const { return placeAt(static_cast<float>(point.x), static_cast<float>(point.y)).index; }

juce::RectangleList<int> TextBox::getTextBounds(juce::Range<int> range) const {
    juce::RectangleList<int> list;
    const RectF a = textArea();
    const float x0 = a.x + offsetX() - (wraps_ ? 0.0f : static_cast<float>(scroll_.position())), y0 = wraps_ ? a.y - static_cast<float>(scroll_.position()) : a.y + (a.h - rowHeight()) / 2.0f;
    const auto& all = rows();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const int from = std::max(all[i].from, range.getStart()), to = std::min(all[i].to, range.getEnd());
        if (from >= to) continue;
        const float left = xOf(from, static_cast<int>(i)), right = xOf(to, static_cast<int>(i));
        list.add(enclosing({x0 + left, y0 + rowHeight() * static_cast<float>(i), right - left, rowHeight()}));
    }
    return list;
}

// ------------------------------------------------------------------------------------------ mouse
void TextBox::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    const juce::Component::SafePointer<juce::Component> alive(this);
    stopComposing();
    if (!settle()) return;
    if (!hasFocus()) {
        startRipple(mouseX(e), mouseY(e));
        enterFocus();
        if (alive == nullptr) return;
    }
    const Place at = placeAt(mouseX(e), mouseY(e));
    dragUnit_ = std::clamp(e.getNumberOfClicks(), 1, 3);
    dragX_ = mouseX(e);
    dragY_ = mouseY(e);
    if (dragUnit_ == 1) {
        go(at.index, e.mods.isShiftDown(), at.rowEnd);
        dragFrom_ = {buffer_.anchor(), buffer_.anchor()};
        return;
    }
    dragFrom_ = dragUnit_ == 3 ? std::pair{buffer_.lineStart(at.index), buffer_.lineEnd(at.index)} : password_ ? std::pair{0, buffer_.size()} : buffer_.wordAt(at.index);
    select(dragFrom_.first, dragFrom_.second);
}

void TextBox::extendTo(float x, float y) {
    const Place at = placeAt(x, y);
    if (dragUnit_ == 1) {
        go(at.index, true, at.rowEnd);
        return;
    }
    // Whole words or lines, always including the one where the drag began.
    const auto unit = dragUnit_ == 3 ? std::pair{buffer_.lineStart(at.index), buffer_.lineEnd(at.index)} : password_ ? std::pair{0, buffer_.size()} : buffer_.wordAt(at.index);
    if (at.index < dragFrom_.first) select(dragFrom_.second, unit.first);
    else select(dragFrom_.first, std::max(dragFrom_.second, unit.second));
}

void TextBox::mouseDrag(const juce::MouseEvent& e) {
    if (dragUnit_ == 0) return;
    dragX_ = mouseX(e);
    dragY_ = mouseY(e);
    if (e.mouseWasDraggedSinceMouseDown()) extendTo(dragX_, dragY_);
    requestFrame();
}

void TextBox::mouseUp(const juce::MouseEvent&) {
    dragUnit_ = 0;
    requestFrame();
}

void TextBox::contextMenu(float x, float y) {
    if (onMenu) {
        fire(onMenu, x, y);
        return;
    }
    if (ui.overlay == nullptr) return;
    const juce::Component::SafePointer<TextBox> self(this);
    stopComposing();
    if (!settle()) return;
    if (const int at = placeAt(x, y).index; at < buffer_.from() || at > buffer_.to() || !buffer_.hasSelection()) select(at, at);
    if (!hasFocus()) enterFocus();
    if (self == nullptr) return;

    const auto item = [&](const char* en, const char* zh, const char* icon, bool enabled, void (*act)(TextBox&)) {
        MenuItem m;
        m.text = ui.tr(en, zh);
        m.icon = icon;
        m.enabled = enabled;
        m.action = [self, act] {
            if (self == nullptr) return;
            if (!self->hasFocus()) self->enterFocus();
            if (self != nullptr) act(*self);
        };
        return m;
    };
    const bool some = buffer_.hasSelection() && !password_, write = !readOnly_;
    std::vector<MenuItem> items;
    items.push_back(item("Undo", "撤销", "arrow-counter-clockwise", write && buffer_.canUndo(), [](TextBox& b) { b.undo(false); }));
    items.push_back(MenuItem::line());
    items.push_back(item("Cut", "剪切", "scissors", write && some, [](TextBox& b) { b.cut(); }));
    items.push_back(item("Copy", "复制", "copy", some, [](TextBox& b) { b.copy(); }));
    items.push_back(item("Paste", "粘贴", "clipboard", write, [](TextBox& b) { b.paste(); }));
    items.push_back(MenuItem::line());
    items.push_back(item("Select all", "全选", "", !isEmpty(), [](TextBox& b) { b.selectAll(); }));
    menuOpen_ = true;
    ui.overlay->showContextMenu(std::move(items), *this, x, y);
}

// --------------------------------------------------------------------------------------- keyboard
bool TextBox::keyPressed(const juce::KeyPress& key) {
    const juce::Component::SafePointer<juce::Component> alive(this);
    if (const auto look = onKey; look && look(key)) return true;
    if (alive == nullptr) return true;
    if (freshFrom_ >= 0 && !settle()) return true;
    if (key.isKeyCode(juce::KeyPress::returnKey) && returnKey(key)) return true;
    if (key.isKeyCode(juce::KeyPress::escapeKey) && escapeKey()) return true;
    if (alive == nullptr || move(key) || edit(key)) return true;
    // A shortcut for the rest of the program, such as save or play: what was typed has to be in the song by then.
    if (key.getModifiers().isCommandDown() && commitsOnLeave && !commit(false)) return true;
    return Control::keyPressed(key);
}

bool TextBox::escapeKey() {
    if (insideFocusScope() && !onCancel) return false;
    const juce::Component::SafePointer<juce::Component> alive(this);
    if (text() != original_) {
        buffer_.reset(toUtf32(original_));
        rowEnd_ = false;
        textChanged();
        if (!settle()) return true;
    }
    leaveFocus();
    if (alive != nullptr) fire(onCancel);
    return true;
}

void TextBox::go(int index, bool extend, bool rowEnd) {
    buffer_.moveTo(index, extend);
    rowEnd_ = rowEnd;
    goalX_.reset();
    caretMoved();
}

void TextBox::goVertically(int by, bool extend) {
    const auto& all = rows();
    const int row = rowOf(buffer_.caret(), rowEnd_), next = row + by;
    if (next < 0 || next >= static_cast<int>(all.size())) {
        go(next < 0 ? 0 : buffer_.size(), extend);
        return;
    }
    const float x = goalX_ ? *goalX_ : xOf(buffer_.caret(), row);
    const RectF a = textArea();
    const Place at = placeAt(a.x + offsetX() + x, a.y + rowHeight() * (static_cast<float>(next) + 0.5f) - static_cast<float>(scroll_.position()));
    go(at.index, extend, at.rowEnd);
    goalX_ = x;
}

bool TextBox::move(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    const bool extend = mods.isShiftDown(), command = mods.isCommandDown(), byWord = kMac ? mods.isAltDown() : command, toEdge = kMac && command;
    const int at = buffer_.caret();
    const Row row = rows()[static_cast<std::size_t>(rowOf(at, rowEnd_))];
    const auto left = [&] { go(buffer_.hasSelection() && !extend ? buffer_.from() : buffer_.previous(at), extend); };
    const auto right = [&] { go(buffer_.hasSelection() && !extend ? buffer_.to() : buffer_.next(at), extend); };
    const auto vertical = [&](int by) { if (wraps_) goVertically(by, extend); else go(by < 0 ? 0 : buffer_.size(), extend); };
    bool moved = true;

    if (key.isKeyCode(juce::KeyPress::leftKey)) {
        if (toEdge) go(row.from, extend);
        else if (byWord) go(password_ ? 0 : buffer_.previousWord(at), extend);
        else left();
    } else if (key.isKeyCode(juce::KeyPress::rightKey)) {
        if (toEdge) go(row.to, extend, row.soft);
        else if (byWord) go(password_ ? buffer_.size() : kMac ? buffer_.nextWordEnd(at) : buffer_.nextWordStart(at), extend);
        else right();
    } else if (key.isKeyCode(juce::KeyPress::homeKey)) {
        go(command ? 0 : row.from, extend);
    } else if (key.isKeyCode(juce::KeyPress::endKey)) {
        if (command) go(buffer_.size(), extend);
        else go(row.to, extend, row.soft);
    } else if (key.isKeyCode(juce::KeyPress::upKey)) {
        if (toEdge) go(0, extend);
        else vertical(-1);
    } else if (key.isKeyCode(juce::KeyPress::downKey)) {
        if (toEdge) go(buffer_.size(), extend);
        else vertical(1);
    } else if (key.isKeyCode(juce::KeyPress::pageUpKey) || key.isKeyCode(juce::KeyPress::pageDownKey)) {
        const int page = std::max(1, static_cast<int>(textArea().h / rowHeight()) - 1);
        vertical(key.isKeyCode(juce::KeyPress::pageUpKey) ? -page : page);
    } else if (kMac && mods.isCtrlDown() && !command && !mods.isAltDown()) {
        // The keys of every native text field on macOS.
        switch (juce::CharacterFunctions::toLowerCase(static_cast<juce::juce_wchar>(key.getKeyCode()))) {
            case 'a': go(row.from, extend); break;
            case 'e': go(row.to, extend, row.soft); break;
            case 'b': left(); break;
            case 'f': right(); break;
            case 'p': vertical(-1); break;
            case 'n': vertical(1); break;
            default: moved = false; break;
        }
    } else {
        moved = false;
    }
    if (moved && getPeer() != nullptr && hasKeyboardFocus(false)) getPeer()->updateInputMethodContextSelection();
    return moved;
}

bool TextBox::edit(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode(), at = buffer_.caret();
    // Windows reports AltGr as Ctrl+Alt; it types characters.
    const bool shift = mods.isShiftDown(), altGr = !kMac && mods.isCtrlDown() && mods.isAltDown(), command = mods.isCommandDown() && !altGr, control = mods.isCtrlDown() && !altGr;
    const auto letter = juce::CharacterFunctions::toLowerCase(static_cast<juce::juce_wchar>(code));

    if (command && !mods.isAltDown()) {
        switch (letter) {
            case 'a': selectAll(); return true;
            case 'c': copy(); return true;
            case 'x': cut(); return true;
            case 'v': paste(); return true;
            case 'z': undo(shift); return true;
            case 'y': undo(true); return true;
            default: break;
        }
    }
    if (!kMac && key.isKeyCode(juce::KeyPress::insertKey) && (command || shift)) {
        if (command) copy();
        else paste();
        return true;
    }
    if (readOnly_) return false;

    if (key.isKeyCode(juce::KeyPress::backspaceKey) || (kMac && control && letter == 'h')) {
        const bool word = kMac ? mods.isAltDown() : command;
        if (buffer_.hasSelection()) erase(buffer_.from(), buffer_.to());
        else if (kMac && command) erase(rows()[static_cast<std::size_t>(rowOf(at, rowEnd_))].from, at);
        else erase(password_ && word ? 0 : word ? buffer_.previousWord(at) : buffer_.previous(at), at);
        return true;
    }
    if (key.isKeyCode(juce::KeyPress::deleteKey) || (kMac && control && letter == 'd')) {
        const bool word = kMac ? mods.isAltDown() : command;
        if (!kMac && shift) cut();
        else if (buffer_.hasSelection()) erase(buffer_.from(), buffer_.to());
        else erase(at, password_ && word ? buffer_.size() : word ? buffer_.nextWordEnd(at) : buffer_.next(at));
        return true;
    }
    if (kMac && control && letter == 'k') {
        const int end = buffer_.lineEnd(at);
        erase(at, end == at ? buffer_.next(at) : end);
        return true;
    }

    char32_t c = static_cast<char32_t>(key.getTextCharacter());
    // Keys made up by tests and AIs carry no character.
    if (c == 0 && code >= 32 && code < 127) c = static_cast<char32_t>(shift ? juce::CharacterFunctions::toUpperCase(static_cast<juce::juce_wchar>(code)) : letter);
    if (command || control || (!kMac && mods.isAltDown() && !altGr) || c < 32 || c == 127 || (c >= 0xE000 && c < 0xF900)) return false;
    // Windows sends characters outside of the basic plane in two halves.
    if (c >= 0xD800 && c < 0xDC00) {
        highSurrogate_ = c;
        return true;
    }
    if (c >= 0xDC00 && c < 0xE000) {
        const char32_t high = std::exchange(highSurrogate_, 0);
        if (high == 0) return true;
        c = 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00);
    }
    type(std::u32string(1, c));
    return true;
}

void TextBox::type(std::u32string_view text) {
    std::u32string in = cleaned(text);
    if (maxLength > 0) {
        const int free = maxLength - (buffer_.size() - (buffer_.to() - buffer_.from()));
        in.resize(std::min(in.size(), static_cast<std::size_t>(std::max(0, free))));
    }
    if (in.empty()) return;
    buffer_.replace(buffer_.from(), buffer_.to(), in, in.size() == 1 ? EditBuffer::Kind::typing : EditBuffer::Kind::other);
    rowEnd_ = false;
    textChanged();
    settle();
}

void TextBox::erase(int from, int to) {
    if (from >= to) return;
    buffer_.replace(from, to, {}, EditBuffer::Kind::erasing);
    rowEnd_ = false;
    textChanged();
    settle();
}

void TextBox::copy() {
    if (buffer_.hasSelection() && !password_) clipboard().write(toUtf8(buffer_.selected()));
}

void TextBox::cut() {
    if (readOnly_ || password_ || !buffer_.hasSelection()) return;
    copy();
    erase(buffer_.from(), buffer_.to());
}

void TextBox::paste() {
    if (readOnly_) return;
    const std::u32string in = toUtf32(clipboard().read());
    if (in.empty()) return;
    buffer_.select(buffer_.anchor(), buffer_.caret());         // an undo step of its own
    type(in);
}

void TextBox::undo(bool redo) {
    if (readOnly_ || !(redo ? buffer_.redo() : buffer_.undo())) return;
    rowEnd_ = false;
    textChanged();
    settle();
}

// ---------------------------------------------------------------------------------------- drawing
void TextBox::drawFace(Canvas& c, RectF r, float radius) {
    const Theme& t = theme();
    const float focus = focusGlow(), wrong = std::clamp(wrong_.value(), 0.0f, 1.0f), lit = std::min(1.0f, std::max(focus, wrong));
    const Color edge = t.accent.mix(t.danger, wrong);
    // The light first: it belongs around the field, not on the text.
    if (lit > 0.01f) c.glow(r, radius, 6.0f, edge.withAlpha(0.28f * t.glow * lit));
    paint::inset(c, t, r, radius, hover() * (1.0f - lit));
    drawRipple(c, r, radius, t.accent.fade(0.7f));
    if (lit > 0.01f) c.outline(r, edge.fade(lit), radius, 1.5f);
}

void TextBox::drawText(Canvas& c) {
    const Theme& t = theme();
    const RectF a = textArea();
    if (a.w <= 0.0f || a.h <= 0.0f) return;
    // An area shows a little more than its rows, so that text on its way out fades instead of being cut.
    const RectF seen = wraps_ ? a.inset(-2.0f, -4.0f) : a.inset(-2.0f, 0.0f);
    const gfx::ScopedClip clip(c, seen);
    const float rowH = rowHeight(), x0 = a.x + offsetX() - (wraps_ ? 0.0f : static_cast<float>(scroll_.position())), y0 = wraps_ ? a.y - static_cast<float>(scroll_.position()) : a.y + (a.h - rowH) / 2.0f;
    const bool active = hasFocus() || menuOpen_ || (pose && pose->focus > 0.0f);

    if (isEmpty()) {
        const float baseline = (rowH + gfx::TextEngine::capHeight(font)) / 2.0f;
        const auto& text = placeholder.in(ui);
        if (wraps_) c.textBlock(font, {a.x, y0, a.w, a.h}, text, t.textFaint);
        else c.text(font, align_ == Align::left ? a.x : align_ == Align::center ? a.cx() : a.right(), y0 + baseline, c.measure(font, text) > a.w ? ui.gfx.text.elide(font, text, a.w) : text, t.textFaint, align_);
    }

    const auto& all = rows();
    const int first = wraps_ ? std::max(0, static_cast<int>(std::floor((seen.y - y0) / rowH))) : 0;
    for (int i = first; i < static_cast<int>(all.size()); ++i) {
        const Row& r = all[static_cast<std::size_t>(i)];
        const float y = y0 + rowH * static_cast<float>(i);
        if (y > seen.bottom()) break;
        const int from = std::max(buffer_.from(), r.from), to = std::min(buffer_.to(), r.to);
        // A selected line break shows as a little extra behind the text.
        const bool withBreak = !r.soft && buffer_.from() <= r.to && buffer_.to() > r.to;
        if (active && buffer_.hasSelection() && (from < to || withBreak)) {
            const float left = xOf(std::min(from, r.to), i), right = xOf(std::max(from, to), i) + (withBreak ? 5.0f : 0.0f);
            c.box({x0 + left - 1.0f, y + 0.5f, right - left + 2.0f, rowH - 1.0f}, t.accent.withAlpha(t.dark ? 0.34f : 0.42f), 2.5f);
        }
        if (password_)
            for (int k = r.from; k < r.to; ++k) c.circle(x0 + xOf(k, i) + font.size * 0.31f, y + rowH / 2.0f, font.size * 0.16f, ink.in(t));
        else {
            c.setVerbatim(true);
            c.text(font, x0, y + (rowH + gfx::TextEngine::capHeight(font)) / 2.0f, r.text, ink.in(t));
            c.setVerbatim(false);
        }
        for (std::size_t k = 0; k < composing_.size(); ++k) {
            const int begin = std::max(composing_[k].first, r.from), end = std::min(composing_[k].second, r.to);
            if (begin >= end) continue;
            // The part that is being converted right now is underlined more strongly.
            const bool current = composing_.size() > 1 && buffer_.caret() > composing_[k].first && buffer_.caret() <= composing_[k].second;
            const float left = xOf(begin, i) + 0.5f, right = xOf(end, i) - 0.5f;
            c.rect({x0 + left, y + rowH - 3.0f, right - left, current ? 2.0f : c.hairline()}, t.accent.fade(current ? 1.0f : 0.8f));
        }
    }

    if (wraps_) paint::fadeEdges(c, seen, t.inset, scroll_.position(), scroll_.limit() - scroll_.position());

    if ((hasFocus() || (pose && pose->focus > 0.0f)) && !readOnly_ && blink_.on) {
        const RectF at = caretArea(buffer_.caret(), rowEnd_);
        c.setSnap(!caretX_.moving());
        c.box({x0 - offsetX() + (caretPlaced_ ? caretX_.value() : at.x) - 0.5f, y0 + at.y, at.w, at.h}, t.accent, 0.75f);
        c.setSnap(true);
    }
}

// ------------------------------------------------------------------------------------- text field
TextField::TextField(UiContext& context, Caption hintText, std::string iconName) : TextBox(context, std::move(hintText), false), icon(std::move(iconName)) {}

RectF TextField::textArea() const {
    const float pad = bare ? 1.0f : std::min(9.0f, area().h * 0.34f), left = icon.empty() ? pad : 26.0f;
    return {left, 0.0f, std::max(0.0f, area().w - left - std::max(pad, trailing)), area().h};
}

void TextField::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    if (!bare) drawFace(c, area(), paint::radius(t, area().h));
    if (!icon.empty()) c.icon(icon, 7.0f, area().cy() - 6.5f, 13.0f, t.textFaint.mix(t.text, 0.7f * std::max(focusGlow(), hover() * 0.6f)));
    drawText(c);
}

bool TextField::returnKey(const juce::KeyPress&) {
    // In a dialog Return belongs to the default button, unless the owner wants to know.
    const bool pass = insideFocusScope() && !onCommit;
    const juce::Component::SafePointer<juce::Component> alive(this);
    if (!commit(true)) return true;
    if (!pass && !staysOnReturn && !insideFocusScope()) leaveFocus();
    return !pass;
}

// ----------------------------------------------------------------------------------- search field
SearchField::SearchField(UiContext& context, Caption hintText) : TextField(context, std::move(hintText), "magnifying-glass"), clear_(context, "x", {"Clear", "清空"}, Button::Look::flat) {
    font = fonts::small;
    staysOnReturn = true;
    clear_.focusable = false;
    clear_.setVisible(false);
    clear_.onClick = [this] {
        const juce::Component::SafePointer<SearchField> alive(this);
        clear();
        if (alive != nullptr) startTyping(false);
    };
    addChildComponent(clear_);
}

void SearchField::resized() {
    const int size = std::min(20, getHeight());
    clear_.setBounds(getWidth() - size - 3, (getHeight() - size) / 2, size, size);
    TextField::resized();
}

void SearchField::tick(double dt) {
    if (clear_.isVisible() == isEmpty()) {
        clear_.setVisible(!isEmpty());
        trailing = isEmpty() ? 0.0f : 26.0f;
    }
    TextField::tick(dt);
}

bool SearchField::escapeKey() {
    if (isEmpty()) return TextField::escapeKey();
    clear();
    return true;
}

// -------------------------------------------------------------------------------------- text area
TextArea::TextArea(UiContext& context, Caption hintText) : TextBox(context, std::move(hintText), true) { addAndMakeVisible(bar_); }

RectF TextArea::textArea() const { return {9.0f, 6.0f, std::max(0.0f, area().w - 9.0f - 12.0f), std::max(0.0f, area().h - 12.0f)}; }

int TextArea::idealHeight(int minRows, int maxRows) const {
    const int n = std::clamp(static_cast<int>(rows().size()), minRows, std::max(minRows, maxRows));
    return static_cast<int>(std::ceil(rowHeight() * static_cast<float>(n))) + 12;
}

void TextArea::resized() {
    bar_.setBounds(getWidth() - ScrollBar::kThickness - 1, 3, ScrollBar::kThickness, getHeight() - 6);
    TextBox::resized();
}

void TextArea::tick(double dt) {
    const double before = scroll_.position();
    TextBox::tick(dt);
    if (scroll_.position() != before) bar_.wake();
}

void TextArea::draw(Canvas& c) {
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    drawFace(c, area(), theme().controlRadius * 1.5f);
    drawText(c);
}

bool TextArea::returnKey(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    if (returnCommits ? !mods.isShiftDown() && !mods.isAltDown() : mods.isCommandDown()) {
        commit(true);
        return true;
    }
    if (isReadOnly()) return false;
    type(U"\n");
    return true;
}

void TextArea::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const float distance = wheelDistance(wheel.deltaY, wheel);
    if (!scroll_.canScroll() || distance == 0.0f || e.mods.isCtrlDown() || e.mods.isCommandDown()) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    scroll_.moveBy(-distance, !wheel.isSmooth && !ui.reducedMotion);
    bar_.wake();
}

}  // namespace bitlody::ui
