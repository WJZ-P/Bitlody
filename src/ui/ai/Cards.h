#pragma once
// What the user has to decide about. These cards stay in place above the field, whatever the conversation shows: a question
// before something dangerous, and a proposal with its two versions to listen to.
#include "assistant/Assistant.h"
#include "ui/ai/Block.h"
#include "ui/ai/Compare.h"
#include "ui/ai/ProposalParts.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

// Slides out of the edge below it. The panel gives it shownHeight() of room.
class Card : public Block {
public:
    using Block::Block;
    int shownHeight() const noexcept { return static_cast<int>(std::lround(static_cast<float>(height_) * std::clamp(shown_.value(), 0.0f, 1.0f))); }
    bool isWanted() const noexcept { return shown_.target() > 0.0f; }
    void tick(double dt) override;

protected:
    void show(bool wanted);
    void drawFace(Canvas& c, Color edge) const;
    int height_ = 0;

private:
    Spring shown_{0.0f, 0.2f, 0.9f};
};

class QuestionCard final : public Card {
public:
    explicit QuestionCard(UiContext& context);
    std::function<void(assistant::Consent)> onAnswer;
    void set(const assistant::Question* question);              // null: nothing to ask

    int heightFor(int width) override;
    void draw(Canvas& c) override;

private:
    std::string title_, detail_;
    std::vector<std::string> titleLines_, detailLines_;
    bool danger_ = false;
    Button yes_, always_, no_;
};

class ProposalCard final : public Card {
public:
    explicit ProposalCard(UiContext& context);

    void refresh();                                             // the proposal or the song has changed
    void compareVersions();                                     // plays; the next time it changes over to the other version
    void languageChanged() { stale_ = true; }
    const Compare& compare() const noexcept { return compare_; }
    const std::vector<ProposalPart>& parts() const noexcept { return parts_; }
    void setPart(std::size_t index, bool wanted);               // takes a part out of the proposal, or back in

    int heightFor(int width) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    static constexpr int kFewParts = 5;
    Proposal* pending() const { return ui.session.proposals().pending(); }
    bool isOff(const ProposalPart& p) const;
    void read();                                                // works out what there is to show
    std::string summaryOf(const ProjectDiff& diff, const Project& before, const Project& after) const;
    void showWhere();
    TickRange heardRange(const ProjectDiff& diff, const Project& before, const Project& after) const;
    int visibleParts() const noexcept;
    int partAt(float y) const noexcept;                         // -1: none, -2: the line that shows the others

    Compare compare_;
    Spinner spinner_;
    IconButton where_;
    Button play_;
    Segmented versions_;
    Button accept_, reject_;

    std::string id_;                                            // of the proposal; kept while the card leaves
    ProjectPtr mine_, branch_;                                  // what the rest was worked out from
    ProjectPtr whole_;                                          // the branch with all of its parts, once some were taken out
    std::set<std::string> off_;                                 // names of these parts, see keyOf()
    std::string title_, what_, note_;
    std::vector<std::string> noteLines_;
    std::vector<ProposalPart> parts_;
    std::vector<std::string> partTexts_;
    bool drafting_ = false, stale_ = true, all_ = false;        // all_: every part is listed, not only the first ones
    float partsY_ = 0.0f, listenY_ = 0.0f;
    int over_ = -3;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::ai
