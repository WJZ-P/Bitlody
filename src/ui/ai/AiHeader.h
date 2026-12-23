#pragma once
// The top of the AI panel: the cat, whose mood follows what happens, who is connected and what they are doing right now,
// how far that is, and the buttons for conversations and settings.
#include "assistant/Assistant.h"
#include "ui/controls/Controls.h"
#include "ui/overlay/Mascot.h"
#include "ui/View.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class AiHeader final : public View {
public:
    AiHeader(UiContext& context, assistant::Assistant& assistant);

    std::function<void()> onSetup;
    std::function<bool()> isTyping;                             // the user is writing something

    static constexpr int kHeight = 66;
    void refresh();                                             // somebody has begun, finished, come or gone
    void cheer();                                               // something went well

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::string hintText() override;

private:
    struct Client { std::string name, version; int calls = 0; };
    std::vector<Client> clients() const;
    void showConversations();
    void showClients();
    Mascot::Mood mood() const;

    assistant::Assistant& assistant_;
    Mascot cat_;
    IconButton stop_, new_, history_, setup_;
    ProgressBar progress_;
    std::string status_;
    bool busy_ = false, connected_ = false;
    double happyUntil_ = -1.0, quietSince_ = -1.0;
    Spring working_{0.0f, 0.2f};
    std::vector<Connection> connections_;
    const void* server_ = nullptr;                              // whose signals these are; only compared
};

}  // namespace bitlody::ui::ai
