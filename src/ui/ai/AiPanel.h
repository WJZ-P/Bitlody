#pragma once
// The AI panel on the right side of the window: the conversation with the built-in assistant, what all AIs have done, what
// waits for a decision, and the page to choose who answers. createAiPanel() in ui/Panels.h makes one.
#include "assistant/Assistant.h"
#include "ui/View.h"
#include "ui/ai/ActivityPanel.h"
#include "ui/ai/AiHeader.h"
#include "ui/ai/Cards.h"
#include "ui/ai/Composer.h"
#include "ui/ai/LiveEdits.h"
#include "ui/ai/SetupPage.h"
#include "ui/ai/Transcript.h"
#include "ui/overlay/Shortcuts.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class AiPanel final : public View, public ShortcutTarget {
public:
    explicit AiPanel(UiContext& context, assistant::AssistantOptions options = {});     // the options are for tests
    ~AiPanel() override;

    assistant::Assistant& assistant() noexcept { return assistant_; }
    // Starts a question about these objects of the song; the user goes on writing.
    void ask(const std::vector<std::string>& subjects, const std::string& text);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::function<void()> actionFor(const std::string& id) override;

private:
    void changed();                                 // something that is shown here; read with the next frame
    void refresh();
    void showSetup(bool show);
    void saveLayout();
    void follow(const Activity& a);

    assistant::Assistant assistant_;
    LiveEdits edits_;
    AiHeader header_;
    Transcript transcript_;
    QuestionCard question_;
    ProposalCard proposal_;
    ActivityPanel activity_;
    Composer composer_;
    SetupPage setup_;

    bool stale_ = true, inSetup_ = false, chosen_ = false;      // chosen_: the user has opened or closed the setup page
    bool chinese_ = true, wasBusy_ = false, opened_ = false;
    double followedAt_ = -10.0;
    std::uint64_t followNext_ = 0;                  // where an AI has worked last, while the view is still on its way
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::ai
