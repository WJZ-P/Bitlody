#include "ui/ai/Cards.h"

#include "api/ErrorText.h"
#include "core/TempoMap.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/ai/Texts.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;

namespace {

constexpr float kPad = 12.0f, kTitleLine = 18.0f, kSmallLine = 16.0f, kPartRow = 22.0f;

std::string keyOf(const ProposalPart& p) { return p.tracks.empty() ? std::string("song") : p.tracks.front().str(); }

}  // namespace

// -------------------------------------------------------------------------------------------- Card
void Card::show(bool wanted) {
    if (wanted == isWanted()) return;
    shown_.set(wanted ? 1.0f : 0.0f);
    if (wanted) setVisible(true);
    requestFrame();
}

void Card::tick(double dt) {
    if (!shown_.moving()) return;
    if (ui.reducedMotion) shown_.snap(shown_.target());
    else shown_.step(dt);
    opacity = std::clamp(shown_.value() * 1.4f - 0.4f, 0.0f, 1.0f);
    if (shown_ <= 0.001f && !isWanted()) setVisible(false);
    if (auto* parent = getParentComponent()) parent->resized();
    requestFrame();
}

void Card::drawFace(Canvas& c, Color edge) const {
    const Theme& t = theme();
    const RectF r{kSide - 2.0f, 2.0f, area().w - 2.0f * kSide + 4.0f, static_cast<float>(height_) - 8.0f};
    gfx::BoxStyle s;
    s.fill = t.panelHeader;
    s.radius = kRadius;
    s.border = edge.fade(0.55f);
    s.shadow = t.shadow.fade(0.7f);
    s.shadowBlur = 7.0f;
    s.shadowY = 2.0f;
    c.box(r, s);
}

// ------------------------------------------------------------------------------------ QuestionCard
QuestionCard::QuestionCard(UiContext& context)
    : Card(context), yes_(context, Caption(), {}, Button::Look::primary), always_(context, {"Always in this chat", "本次对话都允许"}), no_(context, {"No", "不要"}, {}, Button::Look::flat) {
    id = "ai.question";
    yes_.id = "ai.question.yes";
    always_.id = "ai.question.always";
    no_.id = "ai.question.no";
    yes_.tint = &Theme::ai;
    const std::pair<Button*, assistant::Consent> all[] = {{&yes_, assistant::Consent::once}, {&always_, assistant::Consent::always}, {&no_, assistant::Consent::no}};
    for (const auto& [button, consent] : all) {
        button->font = fonts::small;
        button->onClick = [this, answer = consent] { if (const auto tell = onAnswer) tell(answer); };
        addAndMakeVisible(*button);
    }
    setVisible(false);
}

void QuestionCard::set(const assistant::Question* q) {
    show(q != nullptr);
    if (q == nullptr) return;                       // keeps its words while it leaves
    title_ = say(ui, q->title);
    detail_ = say(ui, q->detail);
    danger_ = q->danger;
    yes_.look = danger_ ? Button::Look::danger : Button::Look::primary;
    yes_.setText({q->yes.en, q->yes.zh});
    always_.setVisible(q->canAlways);
    requestFrame();
}

int QuestionCard::heightFor(int width) {
    const float room = static_cast<float>(width) - 2.0f * kSide - 2.0f * kPad - 22.0f;
    titleLines_ = ui.gfx.text.wrap(fonts::strong, title_, room);
    detailLines_ = detail_.empty() ? std::vector<std::string>() : ui.gfx.text.wrap(fonts::small, detail_, room);
    int y = 12 + static_cast<int>(kTitleLine) * static_cast<int>(titleLines_.size()) + (detailLines_.empty() ? 0 : 3 + static_cast<int>(kSmallLine) * static_cast<int>(detailLines_.size())) + 9;
    int x = static_cast<int>(kSide + kPad) + 20;
    for (Button* b : {&yes_, &always_, &no_}) {
        if (!b->isVisible()) continue;
        b->setBounds(x, y, b->idealWidth(), 25);
        x += b->getWidth() + 6;
    }
    height_ = y + 25 + 18;
    return height_;
}

void QuestionCard::draw(Canvas& c) {
    const Theme& t = theme();
    const Color tone = danger_ ? t.danger : t.ai;
    drawFace(c, tone);
    c.icon(danger_ ? "warning.fill" : "hand", kSide + kPad - 3.0f, 13.0f, 15.0f, tone);
    const float x = kSide + kPad + 20.0f, room = area().w - x - kSide - kPad + 4.0f;
    float y = 11.0f;
    for (const auto& line : titleLines_) {
        c.textIn(fonts::strong, {x, y, room, kTitleLine}, line, t.text);
        y += kTitleLine;
    }
    y += 3.0f;
    for (const auto& line : detailLines_) {
        c.textIn(fonts::small, {x, y, room, kSmallLine}, line, t.textDim);
        y += kSmallLine;
    }
}

// ------------------------------------------------------------------------------------ ProposalCard
ProposalCard::ProposalCard(UiContext& context)
    : Card(context), compare_(context), spinner_(context, &Theme::ai), where_(context, "eye", {"Show where it is", "显示位置"}, Button::Look::flat), play_(context, Caption(), "play.fill"),
      versions_(context, {{"before", {}, {"As it is", "原来"}, {"Hear the song as it is", "听原来的"}}, {"after", {}, {"Proposed", "建议"}, {"Hear the song with the proposal", "听建议的"}}}, 1), accept_(context, Caption(), {}, Button::Look::primary),
      reject_(context, Caption(), {}, Button::Look::flat) {
    id = "ai.proposal";
    where_.id = "ai.proposal.where";
    play_.id = "ai.proposal.play";
    versions_.id = "ai.proposal.versions";
    accept_.id = "ai.proposal.accept";
    reject_.id = "ai.proposal.reject";
    spinner_.setInterceptsMouseClicks(false, false);
    where_.iconSize = 14.0f;
    play_.round = true;
    play_.iconSize = 12.0f;
    versions_.tint = &Theme::ai;
    accept_.tint = &Theme::ai;
    accept_.font = reject_.font = fonts::small;
    where_.onClick = [this] { showWhere(); };
    play_.onClick = [this] { compare_.isOn() ? compare_.stop() : compare_.play(compare_.version()); };
    versions_.onChange = [this](int i) { compare_.play(i == 0 ? Compare::Version::before : Compare::Version::after); };
    accept_.onClick = [this] {
        if (const Proposal* p = pending(); p != nullptr && ui.run("proposal_accept", {{"id", p->id}}) && ui.particles != nullptr && !ui.reducedMotion)
            if (const auto* root = getTopLevelComponent()) {
                const RectF at = accept_.areaIn(*root);
                ui.particles->sparkle(at.cx(), at.cy(), theme().ai, 10);
            }
    };
    reject_.onClick = [this] {
        if (!runShortcut(ui, "ai.reject"))
            if (const Proposal* p = pending()) ui.run("proposal_reject", {{"id", p->id}});
    };
    for (View* v : {static_cast<View*>(&spinner_), static_cast<View*>(&where_), static_cast<View*>(&play_), static_cast<View*>(&versions_), static_cast<View*>(&accept_), static_cast<View*>(&reject_)}) addAndMakeVisible(*v);
    setVisible(false);
    connections_.push_back(compare_.changed.connect([this] {
        play_.setIcon(compare_.isOn() ? "stop.fill" : "play.fill");
        play_.setTip(compare_.isOn() ? Caption{"Stop", "停止"} : Caption{"Listen to these bars", "试听这几小节"});
        versions_.setIndex(compare_.version() == Compare::Version::before ? 0 : 1);
        requestFrame();
    }));
    connections_.push_back(shortcuts(ui).changed.connect([this] { stale_ = true; requestFrame(); }));
    play_.setTip({"Listen to these bars", "试听这几小节"});
    refresh();
}

void ProposalCard::refresh() {
    const Proposal* p = pending();
    show(p != nullptr);
    if (p == nullptr) compare_.stop();
    stale_ = true;
    requestFrame();
}

bool ProposalCard::isOff(const ProposalPart& p) const { return off_.count(keyOf(p)) > 0; }

// The bars to listen to: where something changes, whole bars, neither too short to hear it nor too long to wait for.
TickRange ProposalCard::heardRange(const ProjectDiff& diff, const Project& before, const Project& after) const {
    static constexpr int kMost = 16, kLeast = 2;
    const TempoMap time(after);
    TickRange r = placeOf(diff, before, after);
    if (r.end <= r.start && after.loop.enabled) r = {after.loop.start, after.loop.end};
    if (r.end <= r.start) {
        const auto here = static_cast<Tick>(std::max(0.0, ui.engine().transport().tick));
        r.start = here < after.contentEnd() ? here : 0;
        r.end = time.barStart(time.barIndexAt(r.start) + 8);
    }
    int first = time.barIndexAt(r.start), last = time.barIndexAt(std::max(r.start, r.end - 1));
    if (last - first + 1 < kLeast) first = std::max(0, first - 1);              // the bar before leads into it
    last = std::clamp(last, first + kLeast - 1, first + kMost - 1);
    return {time.barStart(first), time.barStart(last + 1)};
}

void ProposalCard::read() {
    Proposal* p = pending();
    if (p == nullptr) return;
    if (p->id != id_) {
        id_ = p->id;
        whole_.reset();
        off_.clear();
        all_ = false;
        branch_.reset();
    }
    const ProjectPtr mine = ui.doc().snapshot(), branch = p->doc->snapshot();
    if (branch != branch_ && branch_ != nullptr && whole_ != nullptr) {         // the AI has gone on with it: what was left out is settled
        whole_.reset();
        off_.clear();
    }
    drafting_ = p->state == Proposal::State::drafting;
    title_ = p->title;
    note_ = p->note;
    if (mine != mine_ || branch != branch_ || stale_) {
        mine_ = mine;
        branch_ = branch;
        const auto merged = [&](const ProjectPtr& theirs) {
            auto song = mergeProjects(*p->base, *mine, *theirs);
            return song ? std::make_shared<const Project>(std::move(*song)) : theirs;
        };
        const ProjectPtr after = merged(branch), all = whole_ ? merged(whole_) : after;
        const ProjectDiff diff = diffProjects(*mine, *after), everything = whole_ ? diffProjects(*mine, *all) : diff;
        parts_ = partsOf(everything, *mine, *all);
        partTexts_.clear();
        for (const auto& part : parts_) partTexts_.push_back(changeText(ui, part.diff, *mine, *all, 1, part.name));
        const BarRange bars = barsOf(*after, placeOf(diff, *mine, *after));
        what_ = summaryOf(diff, *mine, *after);
        if (what_.empty()) what_ = drafting_ ? ui.tr("nothing yet", "还没有内容") : ui.tr("no changes", "没有改动");
        if (bars.first > 0) what_ += " · " + barsText(ui, bars.first, bars.last);
        if (!drafting_) compare_.set(mine, after, heardRange(diff, *mine, *after));
        else compare_.stop();
    }
    const auto& keys = shortcuts(ui);
    const auto withKey = [&](const char* en, const char* zh, const char* shortcut) {
        const std::string key = keys.text(shortcut), tail = key.empty() ? "" : "  " + key;
        return Caption(en + tail, zh + tail);
    };
    accept_.setText(withKey("Accept", "接受", "ai.accept"));
    reject_.setText(withKey("Reject", "放弃", "ai.reject"));
    accept_.setTip({"Take this into the song. It is one undo step", "放进歌曲，算作一步撤销"});
    reject_.setTip({"Drop it. The song stays as it is", "不要了，歌曲保持原样"});
    play_.setEnabled(!drafting_);
    versions_.setEnabled(!drafting_);
    spinner_.setSpinning(drafting_);
    stale_ = false;
}

// The parts below tell what happens to each track, so for several of them their number is enough.
std::string ProposalCard::summaryOf(const ProjectDiff& diff, const Project& before, const Project& after) const {
    std::size_t tracks = 0;
    const ProposalPart* song = nullptr;
    for (const auto& p : parts_) {
        if (isOff(p)) continue;
        tracks += p.tracks.size();
        if (p.tracks.empty()) song = &p;
    }
    if (tracks < 2) return changeText(ui, diff, before, after);
    const std::string text = std::to_string(tracks) + ui.tr(" tracks", " 条轨道");
    return song == nullptr ? text : text + ui.tr(", ", "、") + changeText(ui, song->diff, before, after);
}

void ProposalCard::setPart(std::size_t index, bool wanted) {
    Proposal* p = pending();
    if (p == nullptr || index >= parts_.size() || p->state != Proposal::State::ready || wanted == !isOff(parts_[index])) return;
    if (whole_ == nullptr) whole_ = p->doc->snapshot();
    if (wanted) off_.erase(keyOf(parts_[index]));
    else off_.insert(keyOf(parts_[index]));
    std::vector<const ProposalPart*> out;
    for (const auto& part : parts_)
        if (isOff(part)) out.push_back(&part);
    // The branch itself changes, so that the ghosts, the keys and the pill in the dock all mean the same as this card.
    auto done = p->doc->edit(EditInfo("Choose parts", p->author), [&](Project& branch) -> Result<void> {
        branch = *whole_;
        return {};
    });
    if (done) done = leaveOut(*p, out);
    if (!done && ui.overlay != nullptr) ui.overlay->toast(errorText(done.error(), ui.chinese), Overlay::Tone::error);
    branch_ = p->doc->snapshot();
    stale_ = true;
    ui.session.proposals().touched(*p);
}

void ProposalCard::compareVersions() {
    if (!isWanted() || drafting_) return;
    if (compare_.isOn()) compare_.toggle();
    else compare_.play(compare_.version());
}

void ProposalCard::showWhere() {
    const auto it = std::find_if(parts_.begin(), parts_.end(), [&](const ProposalPart& p) { return !p.tracks.empty() && !isOff(p); });
    if (it == parts_.end()) return;
    // What is new is not in the song yet; its track may be.
    Spot spot = spotOf(it->diff, ui.project());
    if (!spot.any() && ui.project().findTrack(it->tracks.front()) != nullptr) spot.track = it->tracks.front();
    goTo(ui, spot);
}

int ProposalCard::visibleParts() const noexcept {
    const int n = static_cast<int>(parts_.size());
    return n < 2 ? 0 : all_ || n <= kFewParts + 1 ? n : kFewParts;
}

int ProposalCard::heightFor(int width) {
    read();
    const int left = static_cast<int>(kSide + kPad) - 2, right = width - static_cast<int>(kSide + kPad) + 2;
    spinner_.setBounds(left - 1, 12, 14, 14);
    where_.setBounds(right - 22, 8, 24, 24);
    float y = 12.0f + kTitleLine + kSmallLine;
    noteLines_ = note_.empty() ? std::vector<std::string>() : ui.gfx.text.wrap(fonts::small, note_, static_cast<float>(right - left));
    static constexpr std::size_t kMostNote = 3;
    if (noteLines_.size() > kMostNote) {
        noteLines_.resize(kMostNote);
        noteLines_.back() += "…";
    }
    if (!noteLines_.empty()) y += 4.0f + kSmallLine * static_cast<float>(noteLines_.size());
    y += 6.0f;
    partsY_ = y;
    const int rows = visibleParts();
    if (rows > 0) y += kPartRow * static_cast<float>(rows + (rows < static_cast<int>(parts_.size()) ? 1 : 0)) + 6.0f;
    listenY_ = y;
    play_.setBounds(left, static_cast<int>(y), 26, 26);
    versions_.setBounds(left + 34, static_cast<int>(y), std::min(right - left - 34, 180), 26);
    y += 26.0f + 10.0f;
    accept_.setBounds(left, static_cast<int>(y), accept_.idealWidth() + 4, 26);
    reject_.setBounds(accept_.getRight() + 4, static_cast<int>(y), reject_.idealWidth(), 26);
    height_ = static_cast<int>(y) + 26 + 16;
    return height_;
}

void ProposalCard::tick(double dt) {
    Card::tick(dt);
    if (stale_ && isWanted())
        if (auto* parent = getParentComponent()) parent->resized();             // the height may be another one now
}

void ProposalCard::draw(Canvas& c) {
    const Theme& t = theme();
    drawFace(c, t.ai);
    const float left = kSide + kPad - 2.0f, right = area().w - left;
    if (!drafting_) c.icon("sparkle.fill", left - 1.0f, 12.0f, 14.0f, t.ai);
    c.textIn(fonts::strong, {left + 19.0f, 10.0f, right - 28.0f - left - 19.0f, kTitleLine}, title_, t.text);
    c.textIn(fonts::small, {left + 19.0f, 10.0f + kTitleLine, right - left - 19.0f, kSmallLine}, (drafting_ ? std::string(ui.tr("Being prepared: ", "正在准备：")) : std::string()) + what_, t.textDim);
    float y = 12.0f + kTitleLine + kSmallLine + 4.0f;
    for (const auto& line : noteLines_) {
        c.textIn(fonts::small, {left, y, right - left + 2.0f, kSmallLine}, line, t.textDim);
        y += kSmallLine;
    }

    const int rows = visibleParts();
    y = partsY_;
    for (int i = 0; i < rows; ++i, y += kPartRow) {
        const auto& p = parts_[static_cast<std::size_t>(i)];
        const bool off = isOff(p);
        if (over_ == i) c.box({left - 4.0f, y, right - left + 8.0f, kPartRow - 1.0f}, t.raised.fade(0.6f), 5.0f);
        c.icon(off ? "square" : "check-square.fill", left, y + 4.0f, 13.0f, off ? t.textFaint : t.ai);
        const gfx::ScopedAlpha dim(c, off ? 0.5f : 1.0f);
        if (!p.tracks.empty()) c.circle(left + 23.0f, y + kPartRow / 2.0f - 0.5f, 3.0f, t.track(p.color).base);
        const std::string& text = partTexts_[static_cast<std::size_t>(i)];
        const float room = right - left - 32.0f, tail = std::min(c.measure(fonts::small, text), room * 0.6f);
        c.textIn(fonts::small, {left + (p.tracks.empty() ? 19.0f : 31.0f), y, room - tail - 8.0f, kPartRow - 1.0f}, p.tracks.empty() ? ui.tr("Song", "歌曲") : p.name.c_str(), t.text);
        c.textIn(fonts::small, {right - tail - 1.0f, y, tail + 2.0f, kPartRow - 1.0f}, text, t.textDim, Align::right);
    }
    if (rows > 0 && rows < static_cast<int>(parts_.size())) {
        const std::string more = std::to_string(parts_.size() - static_cast<std::size_t>(rows));
        c.textIn(fonts::small, {left + 19.0f, y, right - left - 19.0f, kPartRow - 1.0f}, ui.chinese ? "还有 " + more + " 项…" : more + " more...", over_ == -2 ? t.text : t.textDim);
    }

    // How far it is, below the two versions: rendering first, then the place that is heard.
    const RectF line{static_cast<float>(versions_.getX()) + 2.0f, listenY_ + 29.0f, static_cast<float>(versions_.getWidth()) - 4.0f, 2.0f};
    if (compare_.isOn()) {
        c.box(line, t.inset, 1.0f);
        const float at = compare_.isRendering() ? compare_.progress() : compare_.position();
        c.box({line.x, line.y, std::max(2.0f, line.w * at), line.h}, compare_.isRendering() ? t.textFaint : t.ai, 1.0f);
    }
    const float after = static_cast<float>(versions_.getRight()) + 8.0f;
    if (const float room = right - after; room > 24.0f) {
        const std::string text = compare_.isRendering() ? std::to_string(static_cast<int>(std::lround(compare_.progress() * 100.0f))) + "%" : !compare_.problem().empty() ? compare_.problem() : std::string();
        c.textIn(fonts::small, {after, listenY_, room, 26.0f}, text, t.textFaint);
    }
}

int ProposalCard::partAt(float y) const noexcept {
    const int rows = visibleParts();
    if (rows == 0 || y < partsY_) return -3;
    const int row = static_cast<int>((y - partsY_) / kPartRow);
    return row < rows ? row : row == rows && rows < static_cast<int>(parts_.size()) ? -2 : -3;
}

void ProposalCard::mouseMove(const juce::MouseEvent& e) {
    const int row = partAt(mouseY(e));
    if (row == over_) return;
    over_ = row;
    requestFrame();
}

void ProposalCard::mouseExit(const juce::MouseEvent& e) {
    over_ = -3;
    Card::mouseExit(e);
}

void ProposalCard::mouseUp(const juce::MouseEvent& e) {
    Card::mouseUp(e);
    if (e.mods.isPopupMenu() || !area().contains(mouseX(e), mouseY(e))) return;
    const int row = partAt(mouseY(e));
    if (row == -2) {
        all_ = true;
        stale_ = true;
        requestFrame();
    } else if (row >= 0) {
        setPart(static_cast<std::size_t>(row), isOff(parts_[static_cast<std::size_t>(row)]));
    }
}

std::string ProposalCard::hintText() {
    if (over_ >= 0) return ui.tr("Click to leave this part out, or to take it in again", "点一下可以不要这一部分，再点一下恢复");
    const auto& keys = shortcuts(ui);
    return ui.tr("AI suggests: ", "AI 建议：") + what_ + " · " + keys.text("ai.accept") + ui.tr(" accepts · ", " 接受 · ") + keys.text("ai.reject") + ui.tr(" rejects · V compares", " 放弃 · V 对比前后");
}

}  // namespace bitlody::ui::ai
