#include "ui/ai/Transcript.h"

#include "ui/ai/Bubbles.h"
#include "ui/ai/Steps.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;
using assistant::Entry;

namespace {

// Things to ask, as buttons: rows on an empty page, small ones side by side below an answer.
class SuggestionBlock final : public Block {
public:
    SuggestionBlock(UiContext& context, bool rows) : Block(context), rows_(rows) {}
    std::function<void(const std::string&)> onAsk;

    void set(std::vector<Suggestion> list) {
        if (list == list_) return;
        list_ = std::move(list);
        chips_.clear();
        for (std::size_t i = 0; i < list_.size(); ++i) {
            const auto& s = list_[i];
            auto chip = std::make_unique<Chip>(ui, Caption{s.label.en, s.label.zh}, s.icon);
            chip->id = "ai.suggestion." + std::to_string(i + 1);
            chip->tint = &Theme::ai;
            chip->focusable = false;
            chip->hint = say(ui, s.text);
            chip->tooltip = chip->hint;
            chip->onClick = [this, i] {
                const std::string text = say(ui, list_[i].text);        // the click may replace the list
                if (const auto ask = onAsk) ask(text);
            };
            addAndMakeVisible(*chip);
            chips_.push_back(std::move(chip));
        }
        requestFrame();
    }

    int heightFor(int width) override {
        static constexpr int kHigh = 24, kRowHigh = 26;
        int x = static_cast<int>(kSide), y = 0;
        for (const auto& chip : chips_) {
            const int w = std::min(chip->idealWidth(), width - 2 * static_cast<int>(kSide));
            if (rows_) {
                chip->setBounds((width - w) / 2, y, w, kHigh);
                y += kRowHigh + 3;
                continue;
            }
            if (x > static_cast<int>(kSide) && x + w > width - static_cast<int>(kSide)) {
                x = static_cast<int>(kSide);
                y += kRowHigh;
            }
            chip->setBounds(x, y, w, kHigh);
            x += w + 6;
        }
        return rows_ ? y : y + (chips_.empty() ? 0 : kHigh);
    }

private:
    const bool rows_;
    std::vector<Suggestion> list_;
    std::vector<std::unique_ptr<Chip>> chips_;
};

class WelcomeBlock final : public Block {
public:
    explicit WelcomeBlock(UiContext& context) : Block(context) {}
    int heightFor(int width) override {
        text_ = ui.gfx.text.wrap(fonts::small, ui.tr("I can hear the song and see the project.\nEvery change can be undone.", "我能听到这首歌，也看得到整个工程。\n每一步都可以撤销。"), static_cast<float>(width) - 2.0f * kSide);
        return 104 + 16 * static_cast<int>(text_.size());
    }
    void tick(double dt) override {
        Block::tick(dt);
        if (!ui.reducedMotion && isHovered()) requestFrame();
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const float x = area().w / 2.0f;
        const float lift = isHovered() && !ui.reducedMotion ? 1.0f + static_cast<float>(std::sin(c.time * 4.0)) : 0.0f;
        const float left = std::round(x - 24.0f);
        c.glow({left, 10.0f - lift, 48.0f, 48.0f}, 11.0f, 10.0f, t.ai.withAlpha((0.14f + 0.04f * lift) * t.glow));
        c.brand(left, 10.0f - lift, 48.0f);
        c.textIn(fonts::title, {0.0f, 70.0f, area().w, 22.0f}, ui.tr("What shall we make?", "想做点什么？"), t.text, Align::center);
        float y = 94.0f;
        for (const auto& line : text_) {
            c.textIn(fonts::small, {0.0f, y, area().w, 16.0f}, line, t.textDim, Align::center);
            y += 16.0f;
        }
    }

private:
    std::vector<std::string> text_;
};

}  // namespace

// -------------------------------------------------------------------------------------- transcript
Transcript::Transcript(UiContext& context, assistant::Assistant& assistant, LiveEdits& edits)
    : View(context), assistant_(assistant), edits_(edits), scroll_(context), down_(context, "arrow-down", {"To the end", "回到最新"}) {
    id = "ai.conversation";
    auto sheet = std::make_unique<BlockStack>(ui);
    sheet_ = sheet.get();
    sheet_->onLayout = [this] { layOut(); };
    scroll_.contentHeight = [this](int width) { return sheet_->heightFor(width); };
    scroll_.setContent(std::move(sheet));
    scroll_.edge = &Theme::panel;
    scroll_.onScroll = [this](RectF seen) {
        // Only the hand of the user lets go of the end; an answer that grows does not.
        const bool atEnd = seen.bottom() >= static_cast<float>(sheet_->getHeight()) - 12.0f;
        if (atEnd) stick_ = true;
        else if (scroll_.isScrolling()) stick_ = false;
        requestFrame();
    };
    addAndMakeVisible(scroll_);
    down_.id = "ai.to_end";
    down_.round = true;
    down_.focusable = false;
    down_.iconSize = 13.0f;
    down_.onClick = [this] { toEnd(); };
    addChildComponent(down_);
    connections_.push_back(edits_.changed.connect([this] { refresh(); }));
}

void Transcript::toEnd(bool smooth) {
    stick_ = true;
    scroll_.scrollTo(0.0f, static_cast<float>(sheet_->getHeight()), smooth && !ui.reducedMotion);
    requestFrame();
}

void Transcript::languageChanged() {
    sheet_->blocks.clear();
    shown_.clear();
    refresh();
}

std::vector<Transcript::Wanted> Transcript::wanted() const {
    std::vector<Wanted> out;
    const auto& c = assistant_.conversation();
    if (c.entries.empty()) {
        out.push_back({Kind::welcome});
        out.push_back({Kind::suggestions});
        return out;
    }
    for (std::size_t t = 0; t < c.turns.size(); ++t) {
        const auto& turn = c.turns[t];
        const std::size_t end = t + 1 < c.turns.size() ? c.turns[t + 1].first : c.entries.size();
        for (std::size_t i = turn.first; i < end;) {
            const Entry& e = c.entries[i];
            if (e.kind == Entry::Kind::action) {
                std::size_t n = 1;
                while (i + n < end && c.entries[i + n].kind == Entry::Kind::action) ++n;
                out.push_back({Kind::steps, i, n, t});
                i += n;
                continue;
            }
            if (e.kind == Entry::Kind::user) out.push_back({Kind::user, i, 1, t});
            else if (e.kind == Entry::Kind::notice) out.push_back({Kind::notice, i, 1, t});
            else if (!assistant::trimmed(e.text).empty()) out.push_back({Kind::reply, i, 1, t});
            ++i;
        }
        if (!turn.running && (turn.edits > 0 || !turn.proposal.empty() || turn.usage.total() > 0)) out.push_back({Kind::footer, end, 1, t});
    }
    using assistant::Phase;
    const Phase phase = assistant_.phase();
    if (phase == Phase::thinking || phase == Phase::preparing || phase == Phase::retrying) {
        // In front of what the user has written meanwhile.
        auto place = out.end();
        while (place != out.begin() && std::prev(place)->kind == Kind::user && c.entries[std::prev(place)->from].waiting) --place;
        out.insert(place, {Kind::thinking, 0, 1, c.turns.empty() ? 0 : c.turns.size() - 1});
    } else if (phase == Phase::idle) {
        out.push_back({Kind::suggestions, 0, 1, c.turns.size()});
    }
    return out;
}

std::unique_ptr<Block> Transcript::create(const Wanted& w) {
    switch (w.kind) {
        case Kind::welcome: return std::make_unique<WelcomeBlock>(ui);
        case Kind::user: {
            auto b = std::make_unique<UserBubble>(ui);
            b->onEdit = [this](const std::string& text) { if (onEdit) onEdit(text); };
            return b;
        }
        case Kind::reply: return std::make_unique<ReplyBubble>(ui);
        case Kind::steps: {
            auto b = std::make_unique<StepsBlock>(ui);
            b->onShow = [this](std::uint64_t activity) { if (onShow) onShow(activity); };
            b->hasPlace = [this](std::uint64_t activity) { return hasPlace && hasPlace(activity); };
            return b;
        }
        case Kind::notice: {
            auto b = std::make_unique<NoticeBlock>(ui);
            b->onRetry = [this] { assistant_.retry(); };
            b->onSetup = [this] { if (onSetup) onSetup(); };
            b->onNew = [this] { assistant_.startNew(); };
            return b;
        }
        case Kind::footer: {
            auto b = std::make_unique<TurnFooter>(ui);
            b->onRevert = [this, turn = w.turn] {
                assistant_.revert(turn);
                edits_.refresh();
            };
            return b;
        }
        case Kind::thinking: return std::make_unique<ThinkingLine>(ui);
        case Kind::suggestions: break;
    }
    auto b = std::make_unique<SuggestionBlock>(ui, assistant_.conversation().empty());
    b->onAsk = [this](const std::string& text) { if (onAsk) onAsk(text); };
    return b;
}

std::string Transcript::proposalState(const assistant::Turn& turn) const {
    if (!turn.proposal.empty()) {
        const Proposal* p = ui.session.proposals().find(turn.proposal);
        if (p != nullptr && p->author.name == assistant::Assistant::kName)
            switch (p->state) {
                case Proposal::State::drafting:
                case Proposal::State::ready: return ui.tr("Waits for your decision", "等你决定");
                case Proposal::State::accepted: return ui.tr("Accepted", "已接受");
                case Proposal::State::rejected: return ui.tr("Rejected", "已放弃");
            }
        return {};
    }
    return turn.edits > 0 && turn.reverted ? ui.tr("Taken back", "已撤销") : "";
}

void Transcript::update(const Wanted& w, Block& block) {
    const auto& c = assistant_.conversation();
    const bool newTurn = w.kind == Kind::user && w.turn > 0 && w.from == c.turns[w.turn].first;
    block.gap = newTurn ? 16 : w.kind == Kind::footer ? 3 : 8;
    switch (w.kind) {
        case Kind::user: static_cast<UserBubble&>(block).set(c.entries[w.from]); break;
        case Kind::reply: {
            const bool last = w.from + 1 == c.entries.size() || std::all_of(c.entries.begin() + static_cast<std::ptrdiff_t>(w.from) + 1, c.entries.end(), [](const Entry& e) { return e.waiting; });
            static_cast<ReplyBubble&>(block).set(c.entries[w.from].text, last && assistant_.phase() == assistant::Phase::writing);
            break;
        }
        case Kind::steps: static_cast<StepsBlock&>(block).set(&c.entries[w.from], w.count); break;
        case Kind::notice: {
            const Entry& e = c.entries[w.from];
            const bool last = w.from + 1 == c.entries.size();
            static_cast<NoticeBlock&>(block).set(noticeText(ui, e, assistant_.setup()), e.canRetry && last && !assistant_.isBusy());
            break;
        }
        case Kind::footer: {
            const auto& turn = c.turns[w.turn];
            const bool live = assistant_.canRevert(turn) && edits_.hasTurn(turn.step);
            // An edit that is neither undone here nor in the song any more was undone in another way.
            assistant::Turn seen = turn;
            seen.reverted = turn.edits > 0 && turn.proposal.empty() && !live;
            static_cast<TurnFooter&>(block).set(turn, live, proposalState(seen));
            break;
        }
        case Kind::thinking: static_cast<ThinkingLine&>(block).set(say(ui, assistant_.status()), assistant_.thought()); break;
        case Kind::suggestions: static_cast<SuggestionBlock&>(block).set(suggestionsFor(ui.project(), ui.editor(), c, c.empty() ? 4 : 3)); break;
        case Kind::welcome: break;
    }
}

void Transcript::sync() {
    const auto& c = assistant_.conversation();
    if (c.id != conversation_ && !(conversation_.empty() && c.turns.size() <= 1 && assistant_.isBusy())) {
        sheet_->blocks.clear();                     // another conversation: nothing of it slides in
        shown_.clear();
        first_ = true;
    }
    conversation_ = c.id;

    const auto list = wanted();
    std::size_t same = 0;
    while (same < list.size() && same < shown_.size() && list[same] == shown_[same]) ++same;
    // The line about the thinking comes and goes between blocks that stay.
    while (sheet_->blocks.size() > same) sheet_->blocks.pop_back();
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (i >= sheet_->blocks.size()) {
            auto block = create(list[i]);
            // What was only moved by its neighbours does not come in a second time.
            const bool known = std::find(shown_.begin(), shown_.end(), list[i]) != shown_.end();
            if (!first_ && !known) block->appear();
            sheet_->addAndMakeVisible(*block);
            sheet_->blocks.push_back(std::move(block));
        }
        update(list[i], *sheet_->blocks[i]);
    }
    shown_ = list;
}

void Transcript::layOut() {
    const int before = laidHeight_;
    scroll_.layOut();
    laidHeight_ = sheet_->getHeight();
    if (stick_ && laidHeight_ != before) toEnd(!first_);
    first_ = false;
}

void Transcript::resized() {
    scroll_.setBounds(getLocalBounds());
    down_.setBounds(getWidth() - 40, getHeight() - 38, 28, 28);
    laidHeight_ = 0;                                // the width decides about the heights
    if (!shown_.empty()) {
        const bool stick = stick_;
        scroll_.layOut();
        laidHeight_ = sheet_->getHeight();
        if (stick) toEnd(false);
    }
}

void Transcript::tick(double dt) {
    if (std::exchange(stale_, false)) {
        sync();
        layOut();
    }
    const bool away = !stick_ && sheet_->getHeight() > getHeight() + 40;
    downShown_.set(away ? 1.0f : 0.0f);
    if (ui.reducedMotion) downShown_.snap(downShown_.target());
    else if (downShown_.step(dt)) requestFrame();
    down_.setVisible(downShown_ > 0.01f);
    down_.opacity = downShown_;
    down_.slideY = 6.0f * (1.0f - downShown_);
}

}  // namespace bitlody::ui::ai
