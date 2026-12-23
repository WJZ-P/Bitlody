#pragma once
// Text entry: TextField (one line), SearchField and TextArea (several lines). Editing works as on the
// system the program runs on: mouse, keyboard, clipboard, undo inside of the field, and input methods for
// Chinese and other languages through juce::TextInputTarget.
//
//     auto name = std::make_unique<TextField>(ui, Caption{"Track name", "轨道名称"});
//     name->id = "track.name";
//     name->setText(track.name);
//     name->onCommit = [this](const std::string& text) { ui.run("track_rename", {{"name", text}}); };
//
// onChange runs with every change, but not while an input method is still composing a word. onCommit runs
// when the user is done: with Return, or on leaving a field that was changed. Esc brings the old text back.
#include "ui/controls/Button.h"
#include "ui/controls/Control.h"
#include "ui/controls/EditBuffer.h"
#include "ui/controls/Scroll.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::ui {

// Text clipboard of the system. Tests put functions of their own here, so that they never touch what the user copied.
struct Clipboard {
    std::function<void(const std::string&)> write;
    std::function<std::string()> read;
};
Clipboard& clipboard();

// Base of all text entry. Positions count characters.
class TextBox : public Control, public juce::TextInputTarget {
public:
    ~TextBox() override;

    std::function<void(const std::string& text)> onChange;
    std::function<void(const std::string& text)> onCommit;
    std::function<void()> onCancel;                              // Esc; the old text is back already
    std::function<bool(const juce::KeyPress& key)> onKey;        // sees every key first, true: handled. E.g. arrows for a list of results

    // ---- Options
    Caption placeholder;                                         // shown while empty
    std::function<bool(char32_t)> accepts;                       // characters that may be entered
    int maxLength = 0;                                           // in characters, 0: any
    bool commitsOnLeave = true;                                  // false for a chat box: leaving it must not send anything
    gfx::Font font = gfx::fonts::body;
    Tint ink = &Theme::text;

    // ---- Text
    void setText(const std::string& utf8);                       // from outside, no callback. While the user is typing it only becomes the text that Esc returns to
    std::string text() const;                                    // without a word that is still being composed
    bool isEmpty() const noexcept { return buffer_.size() == 0; }
    void clear() { replaceAll({}); }                             // these two are like typing: they can be undone and call onChange
    void replaceAll(const std::string& utf8);

    void startTyping(bool selectEverything = true);              // takes the keyboard
    void select(int from, int to);                               // the caret ends up at `to`
    void selectAll() { select(0, buffer_.size()); }
    std::pair<int, int> selection() const noexcept { return {buffer_.from(), buffer_.to()}; }
    int caret() const noexcept { return buffer_.caret(); }
    bool isComposing() const noexcept { return !composing_.empty(); }

    void setReadOnly(bool readOnly);
    bool isReadOnly() const noexcept { return readOnly_; }
    void setPassword(bool password);                             // shows dots and never copies
    void setInvalid(bool invalid);                               // red outline: this cannot be used
    bool isInvalid() const noexcept { return invalid_; }

    // ---- View
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void focusGained(FocusChangeType cause) override;
    void focusLost(FocusChangeType cause) override;

    // ---- juce::TextInputTarget
    bool isTextInputActive() const override { return isEnabled() && !readOnly_; }
    juce::Range<int> getHighlightedRegion() const override { return {buffer_.from(), buffer_.to()}; }
    void setHighlightedRegion(const juce::Range<int>& range) override;
    void setTemporaryUnderlining(const juce::Array<juce::Range<int>>& regions) override;
    juce::String getTextInRange(const juce::Range<int>& range) const override;
    void insertTextAtCaret(const juce::String& text) override;
    int getCaretPosition() const override { return buffer_.caret(); }
    juce::Rectangle<int> getCaretRectangleForCharIndex(int index) const override;
    int getTotalNumChars() const override { return buffer_.size(); }
    int getCharIndexForPoint(juce::Point<int> point) const override;
    juce::RectangleList<int> getTextBounds(juce::Range<int> range) const override;
    VirtualKeyboardType getKeyboardType() override { return password_ ? passwordKeyboard : textKeyboard; }

protected:
    TextBox(UiContext& context, Caption placeholder, bool wraps);

    virtual RectF textArea() const = 0;                          // where the text goes
    virtual bool returnKey(const juce::KeyPress& key) = 0;       // true: handled
    virtual bool escapeKey();
    void drawText(Canvas& c);                                    // placeholder, selection, text and caret
    void drawFace(Canvas& c, RectF r, float radius);             // sunken surface with the focus outline
    bool commit(bool always);                                    // false: this box is gone
    void type(std::u32string_view text);                         // as if typed
    void contextMenu(float x, float y) override;
    void finishEditing() override;
    void tabbedInto() override { if (!wraps_) selectAll(); }
    std::string describe() const override { return tooltip.empty() ? placeholder.in(ui) : tooltip; }

    // Text broken into rows; positions are relative to the first row and do not include scrolling.
    struct Row { int from = 0, to = 0; float width = 0.0f; bool soft = false; std::string text; };   // soft: the line goes on in the next row
    const std::vector<Row>& rows() const;
    float rowHeight() const noexcept { return gfx::TextEngine::lineHeight(font); }

    EditBuffer buffer_;
    Scroller scroll_;                                            // sideways in one line, up and down in an area
    Align align_ = Align::left;

private:
    struct Place { int index; bool rowEnd; };                    // rowEnd: at the end of a wrapped row, not at the start of the next
    int rowOf(int index, bool rowEnd) const;
    float xOf(int index, int row) const;
    float offsetX() const;                                       // for centred text
    Place placeAt(float x, float y) const;
    RectF caretArea(int index, bool rowEnd) const;
    void breakRows() const;
    float advance(char32_t c) const;

    void textChanged();                                          // after every change of the buffer
    void caretMoved();                                           // keeps the caret in view
    bool settle();                                               // checks fresh text and tells the owner. false: this box is gone
    std::u32string cleaned(std::u32string_view text) const;
    void stopComposing();
    void leave();
    bool move(const juce::KeyPress& key);
    bool edit(const juce::KeyPress& key);
    void go(int index, bool extend, bool rowEnd = false);
    void goVertically(int rows, bool extend);
    void erase(int from, int to);
    void copy();
    void cut();
    void paste();
    void undo(bool redo);
    void extendTo(float x, float y);
    void wakeCaret();

    struct Blink final : juce::Timer {
        explicit Blink(TextBox& b) : box(b) {}
        void timerCallback() override;
        TextBox& box;
        bool on = true;
        int left = 0;
    };

    const bool wraps_;
    bool readOnly_ = false, password_ = false, invalid_ = false;
    std::string original_, reported_;                            // what Esc returns to, what onChange knows
    std::vector<std::pair<int, int>> composing_;                 // parts of the word an input method is working on
    int freshFrom_ = -1, freshTo_ = -1;                          // arrived from the input method, not checked yet
    char32_t highSurrogate_ = 0;

    mutable std::vector<Row> rows_;
    mutable std::vector<float> x_;                               // of every character in its row
    mutable float brokenAt_ = -1.0f;                             // the width the rows were made for
    mutable bool stale_ = true;

    bool rowEnd_ = false;
    std::optional<float> goalX_;                                 // where the caret wants to be while it moves up and down
    int dragUnit_ = 0;                                           // 1 characters, 2 words, 3 lines, 0: no drag
    std::pair<int, int> dragFrom_{0, 0};
    float dragX_ = 0.0f, dragY_ = 0.0f;
    bool menuOpen_ = false, hadFocus_ = false;
    Spring caretX_{0.0f, 0.07f}, caretY_{0.0f, 0.07f}, wrong_{0.0f, 0.12f};
    bool caretPlaced_ = false;
    Blink blink_{*this};
};

class TextField : public TextBox {
public:
    explicit TextField(UiContext& context, Caption placeholder = {}, std::string icon = {});

    std::string icon;                                            // in front of the text
    bool bare = false;                                           // without the sunken face
    bool staysOnReturn = false;                                  // keeps the keyboard after Return
    void setAlign(Align align) { align_ = align; requestFrame(); }

    void draw(Canvas& c) override;

protected:
    RectF textArea() const override;
    bool returnKey(const juce::KeyPress& key) override;
    float trailing = 0.0f;                                       // room at the right end for derived fields
};

// Magnifier in front, a button to clear it at the end. Esc clears first and leaves second.
class SearchField : public TextField {
public:
    explicit SearchField(UiContext& context, Caption placeholder = {"Search", "搜索"});
    void tick(double dt) override;
    void resized() override;

protected:
    bool escapeKey() override;

private:
    IconButton clear_;
};

// Several lines with wrapping and a scroll bar.
class TextArea : public TextBox {
public:
    explicit TextArea(UiContext& context, Caption placeholder = {});

    bool returnCommits = false;                                  // chat: Return sends, Shift+Return starts a line. Otherwise Ctrl/Cmd+Return commits
    int idealHeight(int minRows = 1, int maxRows = 1000) const;  // to show everything at the current width

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

protected:
    RectF textArea() const override;
    bool returnKey(const juce::KeyPress& key) override;

private:
    ScrollBar bar_{ui, scroll_, true};
};

}  // namespace bitlody::ui
