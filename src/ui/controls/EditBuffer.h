#pragma once
// The text of a text field with caret, selection and undo, but nothing visible. Positions count
// characters (Unicode code points), which is also how JUCE's input methods count.
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::ui {

std::u32string toUtf32(std::string_view utf8);
std::string toUtf8(std::u32string_view text);
bool isCjk(char32_t c) noexcept;              // lines may break before and after these

class EditBuffer {
public:
    const std::u32string& text() const noexcept { return text_; }
    int size() const noexcept { return static_cast<int>(text_.size()); }
    std::u32string_view slice(int from, int to) const noexcept;

    // Different text: the caret goes to the end and the undo history starts over.
    void reset(std::u32string text);

    // ---- Caret and selection. The selection lies between the anchor and the caret.
    int caret() const noexcept { return caret_; }
    int anchor() const noexcept { return anchor_; }
    int from() const noexcept { return std::min(caret_, anchor_); }
    int to() const noexcept { return std::max(caret_, anchor_); }
    bool hasSelection() const noexcept { return caret_ != anchor_; }
    std::u32string_view selected() const noexcept { return slice(from(), to()); }
    void select(int anchor, int caret) noexcept;
    void moveTo(int position, bool extend) noexcept { select(extend ? anchor_ : position, position); }

    // ---- Places to go to from position i
    int next(int i) const noexcept;               // over one visible character: combining marks and emoji sequences stay whole
    int previous(int i) const noexcept;
    int nextWordStart(int i) const noexcept;      // Ctrl+Right on Windows
    int nextWordEnd(int i) const noexcept;        // Option+Right on macOS
    int previousWord(int i) const noexcept;
    std::pair<int, int> wordAt(int i) const noexcept;       // for a double click
    int lineStart(int i) const noexcept;          // lines as separated by '\n'
    int lineEnd(int i) const noexcept;

    // ---- Changes
    enum class Kind { typing, erasing, other };   // typing and erasing join the undo step before them
    // Puts `with` in the place of [from, to) and the caret behind it.
    void replace(int from, int to, std::u32string_view with, Kind kind = Kind::other);
    // An input method rewrites its text many times before the user accepts it. While a composition is open,
    // changes inside of the last step belong to it, so that one undo removes the whole word.
    void openComposition() noexcept { composing_ = true; }
    void closeComposition();

    bool undo();
    bool redo();
    bool canUndo() const noexcept { return done_ > 0; }
    bool canRedo() const noexcept { return done_ < static_cast<int>(steps_.size()); }

private:
    struct Step {
        int at = 0;
        std::u32string removed, inserted;
        int anchor = 0, caret = 0;                // before the change
        Kind kind = Kind::other;
    };
    bool joins(int from, int to, std::u32string_view with, Kind kind) const noexcept;
    std::u32string text_;
    int caret_ = 0, anchor_ = 0;
    std::vector<Step> steps_;
    int done_ = 0;                                // steps_[0 .. done_) are in the text
    bool composing_ = false, sealed_ = true;      // sealed: the next change starts a step of its own
};

}  // namespace bitlody::ui
