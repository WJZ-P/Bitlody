#pragma once
// Who answers? The page that the panel shows while there is nobody, and later when the user wants somebody else: the
// Claude Code that is installed here, Claude with a key, any other server that speaks the OpenAI protocol. Below that,
// how to connect AI programs that work on the song from outside.
#include "assistant/Assistant.h"
#include "ui/ai/Block.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class SetupPage final : public View {
public:
    SetupPage(UiContext& context, assistant::Assistant& assistant);
    ~SetupPage() override;

    std::function<void()> onDone;                   // somebody was chosen
    std::function<void()> onBack;                   // back to the conversation
    void setBack(bool possible);
    void refresh();                                 // the assistant or the connected programs have changed
    void opened(bool look = true);                  // the page has come into view. look: is there a Claude Code?

    void tick(double dt) override;
    void resized() override;

private:
    class Head;
    class Service;
    class ClaudeCode;
    class ClaudeKey;
    class Other;
    class Clients;
    void open(Service* service);

    assistant::Assistant& assistant_;
    ScrollView scroll_;
    BlockStack* stack_;                             // belongs to scroll_, as do the blocks
    Head* head_;
    std::vector<Service*> services_;
    Clients* clients_;
    bool stale_ = true;
};

}  // namespace bitlody::ui::ai
