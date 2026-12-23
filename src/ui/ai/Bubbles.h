#pragma once
// What was said: the bubbles of the user and of the AI, what the AI is thinking right now, and what Bitlody itself has to
// say about a problem.
#include "assistant/Conversation.h"
#include "assistant/Text.h"
#include "ui/ai/Block.h"
#include "ui/ai/Markdown.h"
#include "ui/ai/Texts.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

// Both kinds of bubbles show a small button to copy the text while the pointer is near.
class Bubble : public Block {
public:
    explicit Bubble(UiContext& context);
    void tick(double dt) override;
    void mouseUp(const juce::MouseEvent& e) override;

protected:
    virtual std::string textToCopy() const = 0;
    virtual std::vector<MenuItem> menu() { return {copyItem(ui, textToCopy())}; }
    void placeCopy(RectF bubble, bool onTheRight);
    IconButton copy_;

private:
    Spring near_{0.0f, 0.12f};
};

class UserBubble final : public Bubble {
public:
    explicit UserBubble(UiContext& context) : Bubble(context) {}
    std::function<void(const std::string& text)> onEdit;        // "use this text again"
    void set(const assistant::Entry& entry);

    int heightFor(int width) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    static constexpr std::size_t kFolded = 12;                  // lines that a long text shows at first
    std::string textToCopy() const override { return text_; }
    std::vector<MenuItem> menu() override;
    bool isLong() const noexcept { return lines_.size() > kFolded + 2; }
    std::string text_, about_;
    std::vector<std::string> lines_;
    float width_ = -1.0f;
    RectF bubble_;
    bool open_ = false, waiting_ = false;
    Spring dim_{0.0f, 0.2f};
};

class ReplyBubble final : public Bubble {
public:
    explicit ReplyBubble(UiContext& context) : Bubble(context) {}
    void set(const std::string& text, bool writing);            // writing: more is coming

    int heightFor(int width) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    std::string textToCopy() const override { return text_; }
    std::string text_;
    MarkdownText shown_;
    RectF bubble_;
    int link_ = -1;
    bool writing_ = false;
};

// Three squares that hop, and the last words of what the model tells about its thinking.
class ThinkingLine final : public Block {
public:
    using Block::Block;
    void set(const std::string& status, const std::string& thought);

    int heightFor(int width) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    static constexpr std::size_t kLines = 3;
    std::string status_, thought_;
    std::vector<std::string> lines_;
    float width_ = -1.0f;
};

class NoticeBlock final : public Block {
public:
    explicit NoticeBlock(UiContext& context);
    std::function<void()> onRetry, onSetup, onNew;
    void set(const NoticeText& text, bool canRetry);

    int heightFor(int width) override;
    void draw(Canvas& c) override;

private:
    NoticeText text_;
    bool canRetry_ = false;
    Button retry_, help_;
    RectF box_;                                                 // empty: just a line
    std::vector<std::string> title_, advice_;                   // broken into lines
};

}  // namespace bitlody::ui::ai
