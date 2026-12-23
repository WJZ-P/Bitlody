#pragma once
// What the AI did between two answers: one line that opens into a list. And the end of a turn: take it back, and what it
// has cost.
#include "assistant/Conversation.h"
#include "ui/ai/Block.h"
#include "ui/ai/Texts.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class StepsBlock final : public Block {
public:
    explicit StepsBlock(UiContext& context);
    std::function<void(std::uint64_t activity)> onShow;         // jump to where it happened
    std::function<bool(std::uint64_t activity)> hasPlace;       // if it happened anywhere
    void set(const assistant::Entry* first, std::size_t count);

    int heightFor(int width) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;
    bool isOpen() const noexcept { return open_; }

private:
    struct Step { assistant::Words title; std::uint64_t activity; bool running, ok; };
    static constexpr float kHead = 22.0f, kRow = 21.0f;
    bool opens() const noexcept { return steps_.size() > 1; }
    int rowAt(float y) const noexcept;                          // -1: the head
    bool leads(int row) const;                                  // a click there does something
    std::string summary() const;
    void drawState(Canvas& c, const Step& s, float x, float cy) const;

    std::vector<Step> steps_;
    Spinner spinner_;
    bool open_ = false;
    int over_ = -2;                                             // the row under the pointer; -2: none
    Spring opening_{0.0f, 0.18f};
};

class TurnFooter final : public Block {
public:
    explicit TurnFooter(UiContext& context);
    std::function<void()> onRevert;
    // `state`: what became of a proposal, or that the edits are gone. Empty while they can be taken back.
    void set(const assistant::Turn& turn, bool canRevert, const std::string& state);

    int heightFor(int width) override;
    void draw(Canvas& c) override;
    std::string hintText() override { return cost_.empty() ? std::string() : detail_; }

private:
    Button revert_;
    std::string state_, cost_, detail_;
};

}  // namespace bitlody::ui::ai
