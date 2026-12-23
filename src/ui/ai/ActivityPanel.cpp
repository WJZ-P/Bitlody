#include "ui/ai/ActivityPanel.h"

#include "api/ApiServer.h"
#include "assistant/Tools.h"
#include "core/Diff.h"
#include "ui/ai/Texts.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Floater.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;

void WordButton::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area().inset(press());
    const float rad = paint::radius(t, r.h);
    c.box(r, t.aiSoft.withAlpha(0.8f * std::clamp(hover(), 0.0f, 1.0f)), rad);
    drawRipple(c, r, rad, t.ai);
    drawFocus(c, r, rad);
    c.textIn(font, area(), words_.in(ui), t.ai.mix(t.text, 0.35f * hover()), Align::center);
}

ActivityPanel::ActivityPanel(UiContext& context, LiveEdits& edits)
    : View(context), edits_(edits), edge_(context, false), fold_(context, {"Activity", "操作记录"}, "caret-down", Button::Look::flat), undoTurn_(context, {"Undo last turn", "撤销本轮"}),
      follow_(context, "eye", {"Follow the AI: show every place where it changes something", "跟随 AI：它改到哪里，就显示哪里"}, Button::Look::flat) {
    id = "ai.activity";
    edge_.id = "ai.activity.edge";
    edge_.onBegin = [this] { heightBefore_ = listHeight_; };
    edge_.onDrag = [this](float distance) {
        setListHeight(heightBefore_ - static_cast<int>(distance));
        if (onResize) onResize();
    };
    edge_.onEnd = [this] { if (onResizeEnd) onResizeEnd(); };
    edge_.onReset = [this] {
        setListHeight(195);
        if (onResize) onResize();
        if (onResizeEnd) onResizeEnd();
    };
    fold_.id = "ai.activity.fold";
    fold_.font = fonts::strong;
    fold_.iconSize = 10.0f;
    fold_.align = Align::left;
    fold_.iconTint = &Theme::textFaint;
    fold_.setTip({"Show or hide what AIs have done", "展开或收起 AI 的操作记录"});
    fold_.onClick = [this] {
        setOpen(!open_);
        if (onResize) onResize();
        if (onResizeEnd) onResizeEnd();
    };
    undoTurn_.id = "ai.activity.undo_turn";
    undoTurn_.font = fonts::small;
    undoTurn_.onClick = [this] { takeBackTurn(); };
    follow_.id = "ai.activity.follow";
    follow_.toggles = true;
    follow_.tint = &Theme::ai;
    follow_.iconSize = 13.0f;
    for (Control* b : {static_cast<Control*>(&fold_), static_cast<Control*>(&undoTurn_), static_cast<Control*>(&follow_), static_cast<Control*>(&edge_)}) {
        b->focusable = false;
        addAndMakeVisible(*b);
    }
    addAndMakeVisible(bar_);
    connections_.push_back(ui.session.activity().changed.connect([this](const Activity& a) { changed(a); }));
    connections_.push_back(edits_.changed.connect([this] { updateHeader(); }));
    refresh();
}

// ---------------------------------------------------------------------------------------- the rows
bool ActivityPanel::sameAgain(const Row& last, const Activity& a) const {
    return last.reads && !last.running && last.ok && last.client == a.client && last.command == a.command && last.spot.track == a.track && last.spot.clip == a.clip && last.spot.device == a.device && a.time - last.time < 20.0;
}

// What to say about it. The difference that an edit made is only at hand right after it.
void ActivityPanel::read(Row& r, const Activity& a) const {
    const Command* command = ui.session.commands().find(a.command);
    const Project& song = ui.project();
    r.id = a.id;
    r.edit = a.historyEntry;
    r.client = a.client;
    r.command = a.command;
    r.running = a.running;
    r.ok = a.ok;
    r.error = a.error;
    r.time = a.time;
    if (a.track || a.clip || a.device) r.spot = {a.track, a.clip, a.device};
    r.reads = command == nullptr || command->kind != CommandKind::edit;
    const auto steps = assistant::stepsOf(ui.session.commands(), {std::string(), a.command, a.params, {}});
    r.title = steps.size() == 1 ? say(ui, assistant::describe(steps.front(), song)) : command != nullptr ? ui.tr(command->title, command->titleZh) : a.title;
    if (r.running || !r.ok || !r.change.empty()) return;
    if (r.reads) {
        if (const Clip* c = song.findClip(r.spot.clip); c != nullptr && c->type == ClipType::midi) {
            const std::size_t n = c->midi->notes.size();
            r.change = std::to_string(n) + ui.tr(n == 1 ? " note" : " notes", " 个音符");
        }
        return;
    }

    ProjectPtr before, after;
    const auto& history = ui.doc().history();
    if (a.historyEntry != 0) {
        const auto e = std::find_if(history.rbegin(), history.rend(), [&](const HistoryEntry& h) { return h.id == a.historyEntry; });
        if (e != history.rend()) {
            before = e->before;
            after = e->after;
        }
    } else if (const Proposal* p = ui.session.proposals().pending(); p != nullptr && p->author.name == a.client && !p->doc->history().empty()) {
        before = p->doc->history().back().before;
        after = p->doc->history().back().after;
        r.proposed = true;
    }
    if (before == nullptr) return;
    const ProjectDiff diff = diffProjects(*before, *after);
    if (!r.spot.any()) r.spot = spotOf(diff, *after);
    const BarRange bars = barsOf(*after, placeOf(diff, *before, *after));
    r.change = changeText(ui, diff, *before, *after, 1, r.title);
    if (bars.first > 0) r.change += " · " + barsText(ui, bars.first, bars.last);
}

void ActivityPanel::changed(const Activity& a) {
    const auto it = std::find_if(rows_.rbegin(), rows_.rend(), [&](const Row& r) { return r.id == a.id; });
    if (it != rows_.rend()) {
        read(*it, a);
    } else if (!isInternal || !isInternal(a.id)) {
        const bool first = rows_.empty();
        if (!rows_.empty() && sameAgain(rows_.back(), a)) {
            ++rows_.back().times;
            read(rows_.back(), a);
        } else {
            Row r;
            read(r, a);
            r.appear.restart();
            rows_.push_back(std::move(r));
            static constexpr std::size_t kMost = 500;           // as many as the log keeps
            if (rows_.size() > kMost) rows_.erase(rows_.begin());
        }
        if (first && onResize) onResize();
    }
    if (!a.running && a.historyEntry != 0) edits_.refresh();        // or the new row would call itself taken back for a moment
    updateHeader();
}

void ActivityPanel::refresh() {
    std::vector<Row> old = std::exchange(rows_, {});
    for (const auto& a : ui.session.activity().items()) {
        if (isInternal && isInternal(a.id)) continue;
        if (!rows_.empty() && sameAgain(rows_.back(), a)) {
            ++rows_.back().times;
            read(rows_.back(), a);
            continue;
        }
        Row r;
        read(r, a);
        rows_.push_back(std::move(r));
    }
    // What was proposed can only be told while it is new.
    for (auto& r : rows_) {
        if (!r.change.empty()) continue;
        const auto known = std::find_if(old.begin(), old.end(), [&](const Row& o) { return o.id == r.id; });
        if (known == old.end()) continue;
        r.change = known->change;
        r.proposed = known->proposed;
        r.spot = known->spot;
    }
    updateHeader();
}

void ActivityPanel::leaveOutInternal() {
    const auto gone = std::remove_if(rows_.begin(), rows_.end(), [&](const Row& r) { return isInternal && isInternal(r.id); });
    if (gone == rows_.end()) return;
    rows_.erase(gone, rows_.end());
    updateHeader();
}

std::string ActivityPanel::detailOf(const Row& r) const {
    // A long name of a program leaves room for what it did.
    const std::string who = several_ ? ui.gfx.text.elide(fonts::tiny, r.client, 90.0f) + " · " : std::string();
    std::string text = who;
    text += r.command;
    if (r.running) {
        if (const double p = activityProgress(ui.session, r.id); p >= 0.0) return text + " · " + std::to_string(static_cast<int>(std::lround(p * 100.0))) + "%";
        const double seconds = static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0 - r.time;
        return seconds < 3.0 ? text : text + " · " + std::to_string(static_cast<int>(seconds)) + ui.tr(" s", " 秒");
    }
    if (!r.ok) return r.error.empty() ? text : who + r.error;
    if (r.times > 1) text += " ×" + std::to_string(r.times);
    if (!r.change.empty()) text += " · " + r.change;
    if (r.proposed) text += ui.tr(" (suggested)", "（建议）");
    if (r.edit != 0 && !edits_.has(r.edit)) text += ui.tr(" · taken back", " · 已撤销");
    return text;
}

void ActivityPanel::updateHeader() {
    several_ = std::any_of(rows_.begin(), rows_.end(), [&](const Row& r) { return r.client != rows_.front().client; });
    for (auto& r : rows_) r.live.set(r.edit != 0 && edits_.has(r.edit) ? 1.0f : 0.0f);
    const std::string client = lastClient();
    undoTurn_.setVisible(!client.empty());
    undoTurn_.setTip({"Take back everything that " + client + " did last", "撤销 " + client + " 最近一轮的全部修改"});
    const bool busy = std::any_of(rows_.begin(), rows_.end(), [](const Row& r) { return r.running; });
    if (busy && !ui.reducedMotion) startTimerHz(30);
    else if (busy) startTimerHz(2);
    else stopTimer();
    layOut(!ui.reducedMotion);
    requestFrame();
}

// ------------------------------------------------------------------------------------- what it does
Spot ActivityPanel::placeNow(std::uint64_t activity) const {
    const auto row = std::find_if(rows_.rbegin(), rows_.rend(), [&](const Row& r) { return r.id == activity; });
    if (row == rows_.rend()) return {};
    const Project& song = ui.project();
    Spot s = row->spot;
    if (song.findClip(s.clip) == nullptr) s.clip = {};
    if (s.clip || song.findDevice(s.device) == nullptr) s.device = {};
    if (song.findTrack(s.track) == nullptr) s.track = {};
    return s;
}

bool ActivityPanel::hasPlace(std::uint64_t activity) const { return placeNow(activity).any(); }
void ActivityPanel::show(std::uint64_t activity) { goTo(ui, placeNow(activity)); }

void ActivityPanel::takeBack(const Row& r) {
    if (r.running) ui.run("activity_cancel", {{"id", r.id}});
    else ui.run("activity_revert", {{"id", r.id}});
    edits_.refresh();
}

std::string ActivityPanel::lastClient() const {
    const auto it = std::find_if(rows_.rbegin(), rows_.rend(), [&](const Row& r) { return r.edit != 0 && edits_.has(r.edit); });
    return it == rows_.rend() ? std::string() : it->client;
}

void ActivityPanel::takeBackTurn() {
    if (const std::string client = lastClient(); !client.empty()) ui.run("activity_revert", {{"client", client}});
    edits_.refresh();
}

void ActivityPanel::openMenu(int index, float x, float y) {
    if (ui.overlay == nullptr) return;
    const Row& r = rows_[static_cast<std::size_t>(index)];
    std::vector<MenuItem> items;
    items.push_back(item(ui.tr("Show where", "显示位置"), "eye", [this, id = r.id] { show(id); }));
    items.back().enabled = hasPlace(r.id);
    const bool live = r.edit != 0 && edits_.has(r.edit);
    items.push_back(item(ui.tr("Take back this step", "撤销这一步"), "arrow-counter-clockwise", [this, id = r.id] {
        ui.run("activity_revert", {{"id", id}});
        edits_.refresh();
    }));
    items.back().enabled = live;
    items.push_back(MenuItem::line());
    const auto& all = ui.session.activity().items();
    if (const auto a = std::find_if(all.begin(), all.end(), [&](const Activity& i) { return i.id == r.id; }); a != all.end())
        items.push_back(item(ui.tr("Copy as command", "复制为命令"), "copy", [text = a->command + " " + a->params.dump()] { clipboard().write(text); }));
    ui.overlay->showContextMenu(std::move(items), *this, x, y);
}

// ------------------------------------------------------------------------------------------ layout
void ActivityPanel::setOpen(bool open) {
    open_ = open;
    fold_.setIcon(open ? "caret-down" : "caret-right");
    stick_ = true;
    requestFrame();
}

int ActivityPanel::idealListHeight() const noexcept { return static_cast<int>(kPitch * static_cast<float>(rows_.size())) + 2; }

void ActivityPanel::layOut(bool smooth) {
    edge_.setBounds(0, 0, getWidth(), 7);
    edge_.setVisible(open_ && idealListHeight() > 60);
    fold_.setBounds(6, 4, fold_.idealWidth(), 24);
    follow_.setBounds(getWidth() - 34, 4, 24, 24);
    undoTurn_.setBounds(follow_.getX() - undoTurn_.idealWidth() + 6, 4, undoTurn_.idealWidth(), 24);
    bar_.setBounds(getWidth() - ScrollBar::kThickness, kHeader, ScrollBar::kThickness, std::max(0, getHeight() - kHeader));
    const double view = std::max(0.0f, listArea().h);
    scroll_.setExtent(static_cast<double>(idealListHeight()), view);
    if (stick_) scroll_.moveTo(scroll_.limit(), smooth);
}

RectF ActivityPanel::rowArea(int index) const noexcept { return {10.0f, static_cast<float>(kHeader) + static_cast<float>(index) * kPitch - static_cast<float>(scroll_.position()), area().w - 20.0f, kRow}; }

int ActivityPanel::rowAt(float x, float y) const noexcept {
    if (!open_ || !listArea().contains(x, y) || x < 10.0f || x > area().w - 10.0f) return -1;
    const int row = static_cast<int>((y - static_cast<float>(kHeader) + static_cast<float>(scroll_.position())) / kPitch);
    return row >= 0 && row < static_cast<int>(rows_.size()) && rowArea(row).contains(x, y) ? row : -1;
}

void ActivityPanel::tick(double dt) {
    if (scroll_.moving()) {
        if (ui.reducedMotion) scroll_.finish();
        else scroll_.step(dt);
        requestFrame();
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        Row& r = rows_[i];
        r.hover.set(static_cast<int>(i) == over_ ? 1.0f : 0.0f);
        if (ui.reducedMotion) {
            r.hover.snap(r.hover.target());
            r.live.snap(r.live.target());
            r.appear.finish();
            continue;
        }
        bool moves = r.hover.step(dt);
        moves = r.live.step(dt) || moves;
        moves = r.appear.step(dt) || moves;
        if (moves) requestFrame();
    }
}

void ActivityPanel::timerCallback() {
    if (open_ && isShownIn(*this, nullptr)) requestFrame();
}

// ------------------------------------------------------------------------------------------- looks
void ActivityPanel::draw(Canvas& c) {
    const Theme& t = theme();
    c.rect({10.0f, 3.0f, area().w - 20.0f, 1.0f}, t.lineSoft);
    if (!open_ || rows_.empty()) return;
    const RectF list = listArea();
    const gfx::ScopedClip clip(c, list);
    const int first = std::max(0, static_cast<int>(scroll_.position() / kPitch));
    for (int i = first; i < static_cast<int>(rows_.size()); ++i) {
        RectF r = rowArea(i);
        if (r.y > list.bottom()) break;
        const Row& row = rows_[static_cast<std::size_t>(i)];
        const float in = row.appear.easeOut();
        const gfx::ScopedAlpha alpha(c, in);
        r = r.moved(0.0f, 6.0f * (1.0f - in));
        const float h = row.hover;
        c.box(r, row.running ? t.aiSoft.fade(0.6f) : t.panelHeader.mix(t.raised, 0.45f * h), 6.0f);

        const Color faint = t.textFaint;
        if (row.running) {
            // Little squares in a circle, like the spinner of the other panels.
            for (int k = 0; k < 8; ++k) {
                const double angle = k * 0.7853981634, turn = ui.reducedMotion ? 0.0 : c.time * 1.1 * 8.0;
                const double age = std::fmod(turn - k + 800.0, 8.0) / 8.0;
                c.setSnap(false);
                c.rect({r.x + 17.0f + 5.4f * static_cast<float>(std::sin(angle)) - 1.1f, r.y + 18.0f - 5.4f * static_cast<float>(std::cos(angle)) - 1.1f, 2.2f, 2.2f}, t.ai.fade(1.0f - 0.8f * static_cast<float>(age)));
                c.setSnap(true);
            }
        } else {
            const bool gone = row.edit != 0 && row.live.target() <= 0.0f;
            c.icon(!row.ok ? "warning-circle.fill" : row.reads ? "eye" : gone ? "arrow-counter-clockwise" : "check-circle.fill", r.x + 10.0f, r.y + 11.0f, 14.0f, !row.ok ? t.warn : row.reads || gone ? faint : t.good);
        }
        const float end = r.right() - (row.live > 0.01f || row.running ? 32.0f : 10.0f), x = r.x + 32.0f;
        const bool gone = row.edit != 0 && row.live < 0.5f;
        c.textIn(fonts::body, {x, r.y + 2.0f, end - x, 18.0f}, row.title, gone ? t.textDim : t.text);
        c.textIn(fonts::tiny, {x, r.y + 18.5f, end - x, 14.0f}, detailOf(row), row.ok ? faint : t.warn.mix(t.textDim, 0.4f));
        if (row.live > 0.01f || row.running) {
            const bool hot = i == over_ && onUndo(row, pointerX_);
            if (hot) c.box({r.right() - 29.0f, r.y + 6.0f, 24.0f, 24.0f}, t.raisedHover, 5.0f);
            c.icon(row.running ? "stop.fill" : "arrow-counter-clockwise", r.right() - 24.0f, r.y + 11.0f, 14.0f, (hot ? t.text : t.textDim).fade(row.running ? 1.0f : row.live.value()));
        }
    }
    paint::fadeEdges(c, {0.0f, list.y, area().w - 9.0f, list.h}, t.panel, scroll_.position(), scroll_.limit() - scroll_.position());
}

// ------------------------------------------------------------------------------------------- mouse
void ActivityPanel::mouseMove(const juce::MouseEvent& e) {
    const int row = rowAt(mouseX(e), mouseY(e));
    const bool changes = row != over_ || (row >= 0 && onUndo(rows_[static_cast<std::size_t>(row)], mouseX(e)) != onUndo(rows_[static_cast<std::size_t>(row)], pointerX_));
    pointerX_ = mouseX(e);
    over_ = row;
    if (changes) requestFrame();
}

void ActivityPanel::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    View::mouseExit(e);
}

void ActivityPanel::mouseDown(const juce::MouseEvent& e) {
    View::mouseDown(e);
    if (const int row = rowAt(mouseX(e), mouseY(e)); row >= 0 && e.mods.isPopupMenu()) openMenu(row, mouseX(e), mouseY(e));
}

void ActivityPanel::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    const int index = rowAt(mouseX(e), mouseY(e));
    if (index < 0 || e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown()) return;
    const Row row = rows_[static_cast<std::size_t>(index)];                     // a copy: the list may change
    if (onUndo(row, mouseX(e))) takeBack(row);
    else show(row.id);
}

void ActivityPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const float distance = wheelDistance(wheel.deltaY, wheel);
    if (!open_ || !scroll_.canScroll() || distance == 0.0f) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    scroll_.moveBy(-distance, !wheel.isSmooth && !ui.reducedMotion);
    stick_ = scroll_.target() >= scroll_.limit() - 2.0;
    bar_.wake();
    over_ = -1;
    requestFrame();
}

std::string ActivityPanel::hintText() {
    if (over_ < 0 || over_ >= static_cast<int>(rows_.size())) return {};
    const Row& r = rows_[static_cast<std::size_t>(over_)];
    if (onUndo(r, pointerX_)) return r.running ? ui.tr("Stop this", "停止") : ui.tr("Take back just this step; everything that came later stays", "只撤销这一步，之后的修改都保留");
    const std::string what = !r.error.empty() ? r.error : r.change;
    return r.client + " · " + r.title + (what.empty() ? "" : " · " + what) + (hasPlace(r.id) ? ui.tr(" · click to go there", " · 点击跳到那里") : "");
}

}  // namespace bitlody::ui::ai
