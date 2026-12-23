#include "ui/pianoroll/ProposalBar.h"

#include "api/Session.h"
#include "ui/SongWatch.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::roll {

// A round button on the bar; `strong` for the one that people will want most.
class ProposalBar::Pill final : public Control {
public:
    Pill(UiContext& context, Caption caption, std::string shortcut, std::string icon, bool strong) : Control(context), caption_(std::move(caption)), shortcut_(std::move(shortcut)), icon_(std::move(icon)), strong_(strong) {}

    std::function<void()> onClick;
    bool lit = false;
    void setCaption(Caption caption) { caption_ = std::move(caption); }

    std::string text() const {
        const std::string key = shortcut_.empty() ? std::string() : shortcuts(ui).text(shortcut_);
        return caption_.empty() ? key : caption_.in(ui) + (key.empty() ? "" : " " + key);
    }
    gfx::Font font() const { return strong_ ? gfx::Font{gfx::Face::bold, 11.0f} : gfx::fonts::small; }
    int idealWidth() const {
        const std::string t = text();
        return static_cast<int>(std::ceil((icon_.empty() ? 0.0f : 16.0f) + (t.empty() ? 0.0f : ui.gfx.text.measure(font(), t)))) + (strong_ ? 22 : t.empty() ? 8 : 16);
    }

    void draw(Canvas& c) override {
        const float grow = press() * 0.8f;
        const RectF r = area().inset(grow);
        const float radius = r.h * 0.5f;
        const Color ink = strong_ ? theme().textOnAccent : lit ? theme().ai : theme().textDim.mix(theme().text, hover());
        if (strong_) c.box(r, theme().ai.lighter(0.12f * hover()).darker(0.10f * press()), radius);
        else if (hover() > 0.0f || lit) c.box(r, theme().ai.withAlpha(lit ? 0.26f : 0.14f * hover()), radius);
        drawRipple(c, r, radius, strong_ ? theme().textOnAccent.withAlpha(0.4f) : theme().ai.withAlpha(0.6f));
        const std::string label = text();
        const float width = label.empty() ? 0.0f : c.measure(font(), label), all = width + (icon_.empty() ? 0.0f : 14.0f + (width > 0.0f ? 3.0f : 0.0f));
        float x = r.cx() - all * 0.5f;
        if (!icon_.empty()) {
            c.iconIn(icon_, {x, r.y, 14.0f, r.h}, 13.0f, ink);
            x += 17.0f;
        }
        if (!label.empty()) c.textIn(font(), {x, r.y, width + 1.0f, r.h}, label, ink);
        drawFocus(c, r, radius);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (acceptPress(e)) sink(mouseX(e), mouseY(e));
    }
    void mouseUp(const juce::MouseEvent& e) override {
        rise();
        if (area().contains(mouseX(e), mouseY(e)) && !e.mods.isPopupMenu()) fire(onClick);
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if (!isActivation(key)) return Control::keyPressed(key);
        fire(onClick);
        return true;
    }

private:
    Caption caption_;
    std::string shortcut_, icon_;
    const bool strong_;
};

ProposalBar::ProposalBar(UiContext& context) : View(context) {
    id = "roll.proposal";
    listen_ = std::make_unique<Pill>(ui, Caption(), "", "headphones", false);
    accept_ = std::make_unique<Pill>(ui, Caption{"Accept", "接受"}, "ai.accept", "", true);
    reject_ = std::make_unique<Pill>(ui, Caption{"Reject", "放弃"}, "ai.reject", "", false);
    listen_->id = "roll.proposal.listen";
    accept_->id = "roll.proposal.accept";
    reject_->id = "roll.proposal.reject";
    listen_->setTip({"Listen to before and after\tV", "试听前后对比\tV"});
    listen_->onClick = [this] { if (onListen) onListen(); };
    accept_->onClick = [this] { if (onAccept) onAccept(); };
    reject_->onClick = [this] { if (onReject) onReject(); };
    for (const auto& p : {listen_.get(), accept_.get(), reject_.get()}) addAndMakeVisible(p);
}

ProposalBar::~ProposalBar() = default;

void ProposalBar::show(const NoteChanges& changes, bool drafting) {
    if (!isVisible()) shown_.restart();
    added_ = static_cast<int>(changes.added.size());
    removed_ = static_cast<int>(changes.removed.size());
    changed_ = static_cast<int>(changes.changed.size());
    drafting_ = drafting;
    // Accepting takes over everything the proposal contains, not only what is on show here.
    const Proposal* p = ui.watch->proposal();
    if (p != nullptr && ui.watch->proposed() != nullptr) {
        const std::string all = ui.watch->proposalDiff().summary(ui.project(), *ui.watch->proposed());
        accept_->setTip({"Accept the whole proposal\n" + all, "接受整个建议\n" + all});
    }
    setVisible(true);
    requestFrame();
}

void ProposalBar::setListening(bool active, bool after) {
    active_ = active;
    after_ = after;
    listen_->lit = active && !brief_;
    listen_->setCaption(!brief_ ? Caption() : !active ? Caption{"Compare V", "对比 V"} : after ? Caption{"With it", "改动后"} : Caption{"Without it", "改动前"});
    resized();
    requestFrame();
}

void ProposalBar::setBrief(bool brief) {
    if (brief == brief_) return;
    brief_ = brief;
    accept_->setVisible(!brief);
    reject_->setVisible(!brief);
    setListening(active_, after_);
}

std::string ProposalBar::text() const {
    if (active_) return after_ ? ui.tr("Hearing: with the proposal", "正在听：建议之后") : ui.tr("Hearing: before", "正在听：改动之前");
    if (removed_ == 0 && changed_ == 0) return ui.chinese ? "AI 建议 " + std::to_string(added_) + " 个音符" : "AI suggests " + std::to_string(added_) + (added_ == 1 ? " note" : " notes");
    std::string out = ui.tr("AI suggests", "AI 建议");
    if (added_ > 0) out += " +" + std::to_string(added_);
    if (removed_ > 0) out += " -" + std::to_string(removed_);
    if (changed_ > 0) out += ui.chinese ? " 改 " + std::to_string(changed_) : " ~" + std::to_string(changed_);
    return out;
}

int ProposalBar::leastWidth() const { return brief_ ? listen_->idealWidth() + 6 : 28 + listen_->idealWidth() + accept_->idealWidth() + reject_->idealWidth() + 10; }

int ProposalBar::idealWidth() const { return brief_ ? leastWidth() : leastWidth() + static_cast<int>(std::ceil(ui.gfx.text.measure(gfx::fonts::small, text()))) + 12; }

void ProposalBar::resized() {
    int x = getWidth() - 3;
    for (Pill* p : {reject_.get(), accept_.get(), listen_.get()}) {
        if (!p->isVisible()) continue;
        const int w = p->idealWidth();
        x -= w;
        p->setBounds(x, 3, w, getHeight() - 6);
        x -= 2;
    }
}

void ProposalBar::tick(double dt) {
    if (ui.reducedMotion) shown_.finish();
    if (shown_.step(dt)) requestFrame();
}

void ProposalBar::draw(Canvas& c) {
    opacity = shown_.easeOut();
    slideY = 4.0f * (1.0f - shown_.easeOut());
    const RectF r = area();
    c.box(r, theme().aiSoft, r.h * 0.5f);
    if (brief_) return;
    c.icon("sparkle.fill", 10.0f, r.cy() - 6.5f, 13.0f, theme().ai.withAlpha(drafting_ ? 0.55f + 0.45f * static_cast<float>(std::sin(ui.now * 5.0)) : 1.0f));
    const float right = static_cast<float>(listen_->getX()) - 4.0f;
    if (right > 60.0f) c.textIn(gfx::fonts::small, {28.0f, 0.0f, right - 28.0f, r.h}, text(), theme().text);
}

std::string ProposalBar::hintText() {
    const auto& keys = shortcuts(ui);
    return ui.chinese ? text() + " · " + keys.text("ai.accept") + " 接受 · " + keys.text("ai.reject") + " 放弃 · " + keys.text("ai.compare") + " 对比前后" : text() + " · " + keys.text("ai.accept") + " accepts · " + keys.text("ai.reject") + " rejects · " + keys.text("ai.compare") + " compares";
}

}  // namespace bitlody::ui::roll
