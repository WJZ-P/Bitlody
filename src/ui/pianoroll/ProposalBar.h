#pragma once
// The pill about what an AI proposes for the clip on show: listen, accept, reject. In the dock, which has its own
// buttons for the decision right beside, only listening is left of it.
#include "core/Diff.h"
#include "ui/View.h"
#include "ui/controls/Controls.h"

#include <functional>
#include <memory>
#include <string>

namespace bitlody::ui::roll {

class ProposalBar final : public View {
public:
    static constexpr int kHeight = 26;

    explicit ProposalBar(UiContext& context);
    ~ProposalBar() override;

    std::function<void()> onListen, onAccept, onReject;
    // `after`: the proposal is being heard, `active`: before and after are being compared.
    void show(const NoteChanges& changes, bool drafting);
    void setListening(bool active, bool after);
    void setBrief(bool brief);                          // only the button for listening

    int idealWidth() const;                             // with the text
    int leastWidth() const;                             // the buttons only
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override;

private:
    class Pill;
    std::string text() const;
    std::unique_ptr<Pill> listen_, accept_, reject_;
    int added_ = 0, removed_ = 0, changed_ = 0;
    bool drafting_ = false, active_ = false, after_ = false, brief_ = false;
    Progress shown_{0.18f, false};
};

}  // namespace bitlody::ui::roll
