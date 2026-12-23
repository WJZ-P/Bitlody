#include "ui/ai/Steps.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;

// -------------------------------------------------------------------------------------- StepsBlock
StepsBlock::StepsBlock(UiContext& context) : Block(context), spinner_(context, &Theme::ai) {
    id = "ai.steps";
    spinner_.setInterceptsMouseClicks(false, false);
    spinner_.setBounds(static_cast<int>(kSide) + 3, 4, 14, 14);
    spinner_.setSpinning(false);
    addAndMakeVisible(spinner_);
}

void StepsBlock::set(const assistant::Entry* first, std::size_t count) {
    std::vector<Step> steps;
    steps.reserve(count);
    for (std::size_t i = 0; i < count; ++i) steps.push_back({first[i].title, first[i].activity, first[i].running, first[i].ok});
    const auto same = [](const Step& a, const Step& b) { return a.activity == b.activity && a.running == b.running && a.ok == b.ok && a.title.en == b.title.en; };
    if (steps.size() == steps_.size() && std::equal(steps.begin(), steps.end(), steps_.begin(), same)) return;
    steps_ = std::move(steps);
    spinner_.setSpinning(!steps_.empty() && steps_.back().running);
    requestFrame();
}

int StepsBlock::heightFor(int) { return static_cast<int>(std::ceil(kHead + (static_cast<float>(steps_.size()) * kRow + 4.0f) * std::clamp(opening_.value(), 0.0f, 1.0f))); }

void StepsBlock::tick(double dt) {
    Block::tick(dt);
    if (!opening_.moving()) return;
    if (ui.reducedMotion) opening_.snap(opening_.target());
    else opening_.step(dt);
    requestFrame();
    if (auto* parent = dynamic_cast<View*>(getParentComponent())) parent->resized();
}

std::string StepsBlock::summary() const {
    if (steps_.empty()) return {};
    const Step& last = steps_.back();
    if (steps_.size() == 1 || last.running) return say(ui, last.title);
    // The latest titles, each once.
    const std::size_t failed = static_cast<std::size_t>(std::count_if(steps_.begin(), steps_.end(), [](const Step& s) { return !s.ok; }));
    std::string text = std::to_string(steps_.size()) + ui.tr(" steps", " 步操作");
    if (failed > 0) text += ui.tr(", ", "，") + std::to_string(failed) + ui.tr(" failed", " 步没成功");
    return text + " · " + say(ui, last.title);
}

void StepsBlock::drawState(Canvas& c, const Step& s, float x, float cy) const {
    const Theme& t = theme();
    if (s.running) c.circle(x + 6.0f, cy, 2.5f, t.ai);
    else c.icon(s.ok ? "check" : "x", x, cy - 6.0f, 12.0f, s.ok ? t.good.fade(0.85f) : t.warn);
}

void StepsBlock::draw(Canvas& c) {
    if (steps_.empty()) return;
    const Theme& t = theme();
    const float left = kSide, w = area().w - 2.0f * kSide;
    if (over_ == -1 && leads(-1)) c.box({left, 0.0f, w, kHead}, t.raised.fade(0.5f), 6.0f);
    const bool running = steps_.back().running;
    if (!running) {
        Step all = steps_.back();
        all.ok = std::all_of(steps_.begin(), steps_.end(), [](const Step& s) { return s.ok; });
        drawState(c, all, left + 4.0f, kHead / 2.0f);
    }
    const float x = left + 24.0f, end = left + w - (opens() ? 20.0f : 6.0f);
    c.textIn(fonts::small, {x, 0.0f, end - x, kHead}, summary(), running ? t.text : t.textDim);
    if (opens()) {
        const float turn = std::clamp(opening_.value(), 0.0f, 1.0f);
        c.icon(turn > 0.5f ? "caret-up" : "caret-down", left + w - 16.0f, kHead / 2.0f - 5.0f, 10.0f, t.textFaint);
    }
    if (opening_ <= 0.0f) return;
    float y = kHead + 1.0f;
    c.rect({left + 9.5f, y + 2.0f, 1.0f, static_cast<float>(steps_.size()) * kRow - 6.0f}, t.line.fade(0.7f));
    for (std::size_t i = 0; i < steps_.size(); ++i, y += kRow) {
        if (!c.isVisible({left, y, w, kRow})) continue;
        const Step& s = steps_[i];
        if (over_ == static_cast<int>(i) && leads(over_)) c.box({left + 18.0f, y, w - 18.0f, kRow - 1.0f}, t.raised.fade(0.5f), 5.0f);
        drawState(c, s, left + 24.0f, y + kRow / 2.0f - 0.5f);
        c.textIn(fonts::small, {left + 41.0f, y, w - 47.0f, kRow - 1.0f}, say(ui, s.title), s.ok ? t.textDim : t.text);
    }
}

int StepsBlock::rowAt(float y) const noexcept {
    if (y < kHead || !open_) return -1;
    return std::min(static_cast<int>((y - kHead - 1.0f) / kRow), static_cast<int>(steps_.size()) - 1);
}

bool StepsBlock::leads(int row) const {
    if (row < -1 || steps_.empty()) return false;
    if (row < 0 && opens()) return true;
    const std::uint64_t activity = steps_[static_cast<std::size_t>(std::max(0, row))].activity;
    return activity != 0 && hasPlace && hasPlace(activity);
}

void StepsBlock::mouseMove(const juce::MouseEvent& e) {
    const int row = rowAt(mouseY(e));
    if (row == over_) return;
    over_ = row;
    requestFrame();
}

void StepsBlock::mouseExit(const juce::MouseEvent& e) {
    over_ = -2;
    Block::mouseExit(e);
}

void StepsBlock::mouseUp(const juce::MouseEvent& e) {
    Block::mouseUp(e);
    if (steps_.empty() || e.mods.isPopupMenu() || !area().contains(mouseX(e), mouseY(e))) return;
    const int row = rowAt(mouseY(e));
    if (row < 0 && opens()) {
        open_ = !open_;
        opening_.set(open_ ? 1.0f : 0.0f);
        requestFrame();
        return;
    }
    if (leads(row) && onShow) onShow(steps_[static_cast<std::size_t>(std::max(0, row))].activity);
}

std::string StepsBlock::hintText() {
    if (over_ == -1 && opens()) return open_ ? ui.tr("Click to fold the list", "点一下收起") : ui.tr("Click to see every step", "点一下查看每一步");
    return leads(over_) ? ui.tr("Click to see where it happened", "点一下跳到改动的位置") : "";
}

// -------------------------------------------------------------------------------------- TurnFooter
TurnFooter::TurnFooter(UiContext& context) : Block(context), revert_(context, Caption(), "arrow-counter-clockwise", Button::Look::flat) {
    revert_.id = "ai.turn.revert";
    revert_.font = fonts::small;
    revert_.iconSize = 12.0f;
    revert_.iconTint = &Theme::ai;
    revert_.setTip({"Take back everything the AI did for this request. What you have changed since then stays", "撤销 AI 为这次请求做的全部修改，你之后的修改会保留"});
    revert_.onClick = [this] { if (const auto go = onRevert) go(); };
    addChildComponent(revert_);
}

void TurnFooter::set(const assistant::Turn& turn, bool canRevert, const std::string& state) {
    revert_.setVisible(canRevert);
    revert_.setText({"Undo " + std::to_string(turn.edits) + (turn.edits == 1 ? " edit" : " edits"), "撤销 " + std::to_string(turn.edits) + " 处修改"});
    state_ = canRevert ? std::string() : state;
    const auto& u = turn.usage;
    const std::int64_t all = u.input + u.cacheRead + u.cacheWrite + u.output;
    cost_.clear();
    detail_.clear();
    if (all > 0) {
        cost_ = assistant::tokenText(all) + ui.tr(" tokens", " token") + (turn.priced && !turn.included ? " · " + assistant::costText(turn.dollars) : std::string());
        detail_ = assistant::modelName(turn.model) + (turn.model.empty() ? "" : " · ") + ui.tr("read ", "读入 ") + assistant::tokenText(u.input + u.cacheRead + u.cacheWrite) + ui.tr(" tokens (", " token（") + assistant::tokenText(u.cacheRead) + ui.tr(" of them from the cache), wrote ", " 来自缓存），写出 ") + assistant::tokenText(u.output);
        if (turn.included) detail_ += ui.tr(" · part of your subscription", " · 包含在订阅中");
    }
    requestFrame();
}

int TurnFooter::heightFor(int) {
    revert_.setBounds(static_cast<int>(kSide) - 2, 0, revert_.idealWidth(), 22);
    return 22;
}

void TurnFooter::draw(Canvas& c) {
    const Theme& t = theme();
    if (!state_.empty()) c.textIn(fonts::small, {kSide + 4.0f, 0.0f, area().w * 0.6f, 22.0f}, state_, t.textFaint);
    if (!cost_.empty()) c.textIn(fonts::tiny, {area().w * 0.5f, 0.0f, area().w * 0.5f - kSide - 2.0f, 22.0f}, cost_, t.textFaint, Align::right);
}

}  // namespace bitlody::ui::ai
