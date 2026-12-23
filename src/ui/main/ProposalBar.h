#pragma once
// The pill with which people decide about what an AI proposes: how much it is, accept, reject. Slides in when a
// proposal begins; while the AI is still working on it, the pill says so and can already be used.
#include "ui/controls/Controls.h"

#include <string>
#include <vector>

namespace bitlody::ui {

// "8 notes", "2 tracks, 14 notes": the size of a proposal in a few words, the biggest thing first.
std::string proposalSize(UiContext& ui);

class ProposalBar final : public View, private juce::Timer {
public:
    explicit ProposalBar(UiContext& context);

    static constexpr int kHeight = 26;
    int idealWidth() const;                         // with the text
    int leastWidth() const;                         // just the buttons
    bool wanted() const noexcept { return shown_.target() > 0.0f; }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override;

private:
    void timerCallback() override { requestFrame(); }       // while the AI is still writing its star breathes; slowly is enough
    void refresh();
    std::string text_;
    Button accept_, reject_;
    bool drafting_ = false;
    Spring shown_{0.0f, 0.18f, 0.9f};
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui
