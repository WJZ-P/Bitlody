#include "ui/main/ProposalBar.h"

#include "ui/SongWatch.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr float kIcon = 13.0f, kTextX = 29.0f;
constexpr int kButton = 20, kEnd = 6;

std::string counted(const UiContext& ui, std::size_t n, const char* one, const char* many, const char* zh) {
    return std::to_string(n) + (ui.chinese ? std::string(" ") + zh : std::string(" ") + (n == 1 ? one : many));
}

}  // namespace

std::string proposalSize(UiContext& ui) {
    if (ui.watch->proposal() == nullptr) return {};
    const ProjectDiff& d = ui.watch->proposalDiff();
    std::size_t notes = 0;
    for (const auto& n : d.notes) notes += n.added.size() + n.removed.size() + n.changed.size();
    const std::size_t tracks = d.tracksAdded.size() + d.tracksRemoved.size(), clips = d.clipsAdded.size() + d.clipsRemoved.size() + d.clipsChanged.size();
    const std::size_t devices = d.devicesAdded.size() + d.devicesRemoved.size() + d.devicesChanged.size(), lanes = d.lanesAdded.size() + d.lanesRemoved.size() + d.lanesChanged.size();
    std::vector<std::string> parts;
    if (tracks > 0) parts.push_back(counted(ui, tracks, "track", "tracks", "条轨道"));
    if (clips > 0) parts.push_back(counted(ui, clips, "clip", "clips", "个片段"));
    if (notes > 0) parts.push_back(counted(ui, notes, "note", "notes", "个音符"));
    if (devices > 0) parts.push_back(counted(ui, devices, "device", "devices", "个设备"));
    if (lanes > 0) parts.push_back(counted(ui, lanes, "automation lane", "automation lanes", "条自动化"));
    if (!d.tracksChanged.empty()) parts.push_back(counted(ui, d.tracksChanged.size(), "mixer setting", "mixer settings", "处混音"));
    if (parts.empty()) return d.empty() ? std::string() : ui.tr("changes to the song", "歌曲设置");
    return parts.size() == 1 ? parts[0] : parts[0] + ui.tr(", ", "、") + parts[1];
}

ProposalBar::ProposalBar(UiContext& context) : View(context), accept_(context, {"Accept", "接受"}, {}, Button::Look::primary), reject_(context, {"Reject", "放弃"}, {}, Button::Look::flat) {
    id = "proposal";
    accept_.id = "proposal.accept";
    accept_.tint = &Theme::ai;
    accept_.font = {gfx::Face::bold, 11.0f};
    accept_.onClick = [this] { runShortcut(ui, "ai.accept"); };
    reject_.id = "proposal.reject";
    reject_.font = fonts::small;
    reject_.onClick = [this] { runShortcut(ui, "ai.reject"); };
    for (Button* b : {&accept_, &reject_}) {
        b->focusable = false;
        addAndMakeVisible(*b);
    }
    connections_.push_back(ui.watch->proposalChanged.connect([this] { refresh(); }));
    connections_.push_back(shortcuts(ui).changed.connect([this] { refresh(); }));
    refresh();
    shown_.snap(shown_.target());
    setVisible(shown_ > 0.0f);
}

void ProposalBar::refresh() {
    const Proposal* p = ui.watch->proposal();
    shown_.set(p != nullptr ? 1.0f : 0.0f);
    requestFrame();
    drafting_ = p != nullptr && p->state == Proposal::State::drafting;
    if (drafting_ && !ui.reducedMotion) startTimerHz(12);
    else stopTimer();
    if (p == nullptr) return;                       // keeps its words while it leaves
    setVisible(true);
    const std::string size = proposalSize(ui), author = p->author.name.empty() ? "AI" : p->author.name;
    text_ = drafting_ ? author + ui.tr(" is preparing ", " 正在准备") + (size.empty() ? ui.tr("a proposal", "建议") : (ui.chinese ? " " + size : size)) : ui.tr("AI suggests ", "AI 建议 ") + (size.empty() ? p->title : size);
    accept_.setText({"Accept " + shortcuts(ui).text("ai.accept"), "接受 " + shortcuts(ui).text("ai.accept")});
    reject_.setText({"Reject " + shortcuts(ui).text("ai.reject"), "放弃 " + shortcuts(ui).text("ai.reject")});
    accept_.setTip({"Take the proposal into the song: " + p->title, "把建议放进歌曲：" + p->title});
    reject_.setTip({"Drop the proposal, the song stays as it is", "放弃建议，歌曲保持原样"});
    resized();
    if (auto* parent = getParentComponent()) parent->resized();
}

int ProposalBar::leastWidth() const { return static_cast<int>(kTextX) + accept_.idealWidth() + reject_.idealWidth() - 16 + kEnd; }

int ProposalBar::idealWidth() const { return leastWidth() + static_cast<int>(std::ceil(ui.gfx.text.measure(fonts::small, text_))) + 10; }

std::string ProposalBar::hintText() {
    if (text_.empty()) return {};
    const auto& keys = shortcuts(ui);
    return text_ + " · " + keys.text("ai.accept") + ui.tr(" accepts · ", " 接受 · ") + keys.text("ai.reject") + ui.tr(" rejects", " 放弃");
}

void ProposalBar::resized() {
    const int y = (getHeight() - kButton) / 2, no = reject_.idealWidth() - 10, yes = accept_.idealWidth() - 6;
    reject_.setBounds(getWidth() - no - kEnd, y, no, kButton);
    accept_.setBounds(reject_.getX() - yes - 2, y, yes, kButton);
}

void ProposalBar::tick(double dt) {
    if (ui.reducedMotion) shown_.snap(shown_.target());
    else if (shown_.step(dt)) requestFrame();
    opacity = std::clamp(shown_.value(), 0.0f, 1.0f);
    slideX = (1.0f - shown_) * 24.0f;
    if (shown_ <= 0.001f && shown_.target() <= 0.0f && isVisible()) setVisible(false);
}

void ProposalBar::draw(Canvas& c) {
    const RectF r = area();
    c.box(r, theme().aiSoft, r.h / 2.0f);
    const float breath = drafting_ && !ui.reducedMotion ? 0.65f + 0.35f * static_cast<float>(std::sin(c.time * 4.0)) : 1.0f;
    c.icon("sparkle.fill", 10.0f, r.cy() - kIcon / 2.0f, kIcon, theme().ai.fade(breath));
    if (const float room = static_cast<float>(accept_.getX()) - kTextX - 6.0f; room > 30.0f) c.textIn(fonts::small, {kTextX, 0.0f, room, r.h}, text_, theme().text);
}

}  // namespace bitlody::ui
