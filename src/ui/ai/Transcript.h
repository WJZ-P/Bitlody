#pragma once
// The conversation: everything that was said and done, the newest at the bottom. It stays there while an answer comes in,
// unless the user has scrolled up to read; then a small button leads back.
#include "assistant/Assistant.h"
#include "ui/ai/Block.h"
#include "ui/ai/LiveEdits.h"
#include "ui/ai/Suggestions.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class Transcript final : public View {
public:
    Transcript(UiContext& context, assistant::Assistant& assistant, LiveEdits& edits);

    std::function<void(const std::string& text)> onAsk;         // a suggestion was clicked
    std::function<void(const std::string& text)> onEdit;        // a text goes back into the field
    std::function<void(std::uint64_t activity)> onShow;         // where did that happen?
    std::function<bool(std::uint64_t activity)> hasPlace;       // did it happen anywhere?
    std::function<void()> onSetup;

    void refresh() { stale_ = true; requestFrame(); }           // anything in the conversation, or the situation, has changed
    void languageChanged();
    void toEnd(bool smooth = true);

    void tick(double dt) override;
    void resized() override;

private:
    enum class Kind { welcome, user, reply, steps, notice, footer, thinking, suggestions };
    struct Wanted {
        Kind kind;
        std::size_t from = 0, count = 1;                        // entries
        std::size_t turn = 0;
        friend bool operator==(const Wanted& a, const Wanted& b) noexcept { return a.kind == b.kind && a.from == b.from && a.turn == b.turn; }
    };
    std::vector<Wanted> wanted() const;
    void sync();
    std::unique_ptr<Block> create(const Wanted& w);
    void update(const Wanted& w, Block& block);
    void layOut();
    std::string proposalState(const assistant::Turn& turn) const;

    assistant::Assistant& assistant_;
    LiveEdits& edits_;
    ScrollView scroll_;
    BlockStack* sheet_;                                         // belongs to scroll_
    IconButton down_;
    Spring downShown_{0.0f, 0.15f};
    std::vector<Wanted> shown_;
    std::string conversation_;                                  // its id
    bool stale_ = true, stick_ = true, first_ = true;
    int laidHeight_ = 0;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::ai
