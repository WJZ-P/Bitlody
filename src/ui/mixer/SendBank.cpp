#include "ui/mixer/SendBank.h"

#include "core/Edit.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

namespace {

constexpr int kLargeCell = 33, kSmallCell = 22, kLargeRow = 44, kSmallRow = 35, kButtonRow = 20;
constexpr float kLargeKnob = 12.0f, kSmallKnob = 9.0f;

const Send* sendTo(const Track& track, TrackId target) noexcept {
    for (const auto& s : track.sends)
        if (s.target == target) return &s;
    return nullptr;
}

// "+3": a round place like that of a knob. Opens the popup with all of them.
class MoreSends final : public Control {
public:
    explicit MoreSends(UiContext& context) : Control(context) { focusable = false; }
    std::function<void()> onPress;
    void setCount(int count) {
        text_ = "+" + std::to_string(count);
        requestFrame();
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const float r = std::min(area().w, 20.0f) / 2.0f - press(), x = area().cx(), y = kSmallKnob + 1.0f;
        c.circle(x, y, r, t.inset.mix(t.raisedHover, hover()));
        c.text(gfx::fonts::tiny, x, y + gfx::TextEngine::capHeight(gfx::fonts::tiny) / 2.0f, text_, t.textDim.mix(t.text, hover()), Align::center);
        drawRipple(c, {x - r, y - r, 2.0f * r, 2.0f * r}, r, t.text.fade(0.5f));
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        sink(mouseX(e), mouseY(e));
        fire(onPress);
    }
    void mouseUp(const juce::MouseEvent&) override { rise(); }

private:
    std::string text_;
};

// All sends of a track, for strips with more returns than places.
class AllSends final : public View {
public:
    AllSends(UiContext& context, TrackId track) : View(context), track_(track), bank_(context, true) {
        bank_.partners = [this] { return ui.editor().isSelected(track_) ? ui.editor().selectedTracks() : std::vector<TrackId>{track_}; };
        bank_.owner = [this] {
            const Track* t = song_->findTrack(track_);
            return t != nullptr ? t->name : std::string();
        };
        addAndMakeVisible(bank_);
        const int returns = static_cast<int>(std::count_if(ui.project().tracks.begin(), ui.project().tracks.end(), [](const auto& t) { return t->type == TrackType::fxReturn; }));
        const int width = std::min(returns, 5) * 40;
        setSize(width + 16, SendBank::heightFor(returns, width, true) + 14);
        refresh();
    }
    void resized() override { bank_.setBounds(getLocalBounds().reduced(8, 7)); }
    void tick(double) override {
        if (song_ != ui.doc().snapshot()) refresh();
        bank_.update();
    }

private:
    void refresh() {
        song_ = ui.doc().snapshot();
        if (const Track* t = song_->findTrack(track_)) bank_.setTrack(*song_, *t, nullptr);
    }
    const TrackId track_;
    ProjectPtr song_;
    SendBank bank_;
};

}  // namespace

SendBank::SendBank(UiContext& context, bool showsAll) : View(context), showsAll_(showsAll) {
    setInterceptsMouseClicks(false, true);       // between the knobs is the strip
}
SendBank::~SendBank() = default;

SendBank::Grid SendBank::gridFor(int returns, int width, bool all) noexcept {
    Grid g;
    const int n = std::max(1, returns), large = std::max(1, width / kLargeCell), small = std::max(2, width / kSmallCell);
    const bool roomy = all || n <= large;
    g.radius = roomy ? kLargeKnob : kSmallKnob;
    g.rowHeight = roomy ? kLargeRow : kSmallRow;
    g.columns = std::min(n, roomy ? large : small);
    g.rows = (n + g.columns - 1) / g.columns;
    if (!all) g.rows = std::min(g.rows, 2);
    g.places = g.columns * g.rows;
    return g;
}

int SendBank::heightFor(int returns, int width, bool all) noexcept {
    if (returns == 0) return kButtonRow;
    const Grid g = gridFor(returns, width, all);
    return g.rows * g.rowHeight;
}

// ------------------------------------------------------------------------------------------- song
void SendBank::setTrack(const Project& song, const Track& track, const Track* proposed) {
    const bool other = track_ != track.id;
    track_ = track.id;
    if (other) cells_.clear();
    std::vector<std::unique_ptr<Cell>> old = std::move(cells_);
    cells_.clear();
    bool moved = other;
    for (const auto& t : song.tracks) {
        if (t->type != TrackType::fxReturn) continue;
        std::unique_ptr<Cell> cell;
        for (auto& c : old)
            if (c != nullptr && c->target == t->id) cell = std::move(c);
        if (cell == nullptr) {
            cell = std::make_unique<Cell>();
            cell->target = t->id;
            moved = true;
        }
        cell->possible = t->id != track.id && edit::canSendTo(song, track.id, t->id);
        if (!cell->possible && cell->knob != nullptr) {
            cell->param = nullptr;
            cell->knob = nullptr;
        }
        if (cell->possible && (cell->knob == nullptr || cell->name != t->name)) {
            cell->name = t->name;
            makeKnob(*cell);
            moved = true;
        }
        cell->color = t->color;
        const Send* send = sendTo(track, t->id);
        cell->exists = send != nullptr;
        cell->proposed.reset();
        if (proposed != nullptr && cell->possible) {
            const auto level = [](const Send* s) { return s != nullptr && s->enabled ? s->levelDb : kSilenceDb; };
            if (const double then = level(sendTo(*proposed, t->id)); then != level(send)) cell->proposed = then;
        }
        if (cell->knob != nullptr) {
            const bool on = send != nullptr && send->enabled;
            cell->knob->tint = on ? Tint::track(t->color) : Tint(&Theme::textFaint);
            cell->knob->setState(on, send != nullptr && send->preFader);
            if (send == nullptr) cell->knob->setValue(kSilenceDb);
        }
        cells_.push_back(std::move(cell));
    }
    moved = moved || std::any_of(old.begin(), old.end(), [](const auto& c) { return c != nullptr; });
    if (moved || (cells_.empty() && first_ == nullptr)) resized();
    requestFrame();
}

void SendBank::makeKnob(Cell& cell) {
    const TrackId target = cell.target;
    ParamSpec spec = *mixerParam("send:");
    spec.nameZh = "发送到 " + cell.name;
    spec.name = "Send to " + cell.name;
    if (cell.knob != nullptr) {
        cell.knob->setSpec(std::move(spec));     // the return has another name now
        return;
    }
    cell.knob = std::make_unique<SendKnob>(ui);
    SendKnob& knob = *cell.knob;
    knob.setSpec(std::move(spec));
    knob.id = "mixer." + track_.str() + ".send." + target.str();
    knob.onPress = [this](juce::ModifierKeys mods) { if (onPress) onPress(mods); };
    knob.owner = [this] { return owner ? owner() : std::string(); };
    cell.param = std::make_unique<SongParam>(knob, track_, ParamRef{{}, "send:" + target.str()});
    cell.param->partners = [this, k = &knob] { return partners && !k->movesAlone() ? partners() : std::vector<TrackId>(); };
    cell.param->onMenuItems = [this, target](std::vector<MenuItem>& items) { addMenuItems(target, items); };
    // The first movement creates the send, or switches it on; then there is something to turn.
    knob.onBegin = [this, target, begin = std::move(knob.onBegin)] {
        switchOn(target);
        if (begin) begin();
    };
    knob.groupDrags([this, target] {
        const Track* t = ui.project().findTrack(target);
        return ui.tr("Send to ", "发送到 ") + (t != nullptr ? t->name : std::string());
    });
    addAndMakeVisible(knob);
}

void SendBank::switchOn(TrackId target) {
    const Track* track = ui.project().findTrack(track_);
    const Send* now = track != nullptr ? sendTo(*track, target) : nullptr;
    if (track == nullptr || (now != nullptr && now->enabled)) return;
    Send send{target, kSilenceDb};
    if (now != nullptr) send = *now;
    send.enabled = true;
    // With the key that SongParam uses, so that a turn of the wheel stays one step of undo.
    ui.edit(ui.tr("Send", "发送"), "param:" + track_.str() + "::send:" + target.str(), [&](Project& p) { (void)edit::setSend(p, track_, send); });
}

void SendBank::update() {
    for (auto& cell : cells_)
        if (cell->param != nullptr && cell->exists) cell->param->update();
}

// ------------------------------------------------------------------------------------------ menus
void SendBank::addMenuItems(TrackId target, std::vector<MenuItem>& items) {
    const Track* track = ui.project().findTrack(track_);
    const Track* there = ui.project().findTrack(target);
    if (track == nullptr || there == nullptr) return;
    const Send* send = sendTo(*track, target);
    const Json which = {{"track", track_.str()}, {"to", target.str()}};
    const auto with = [&which](const char* key, bool value) { Json p = which; p[key] = value; return p; };
    const bool on = send != nullptr && send->enabled, pre = send != nullptr && send->preFader;
    items.push_back(MenuItem::line());
    items.push_back(commandItem(ui, "send_set", with("on", !on), {}, ui.tr("Send is on", "启用发送")));
    items.back().checked = on;
    items.push_back(commandItem(ui, "send_set", with("pre_fader", !pre), {}, ui.tr("Before the fader", "推子前")));
    items.back().checked = pre;
    if (send != nullptr) items.push_back(commandItem(ui, "send_set", with("remove", true), "x", ui.tr("Remove the send", "移除发送")));
    UiContext* u = &ui;
    items.push_back(item(ui.tr("Go to ", "转到 ") + there->name, "arrow-elbow-down-right", [u, target] { selectTrack(*u, target); }));
}

void SendBank::addReturn(const std::string& sound, const std::string& name) {
    const TrackId selected = ui.editor().track;
    ui.doc().beginGroup(EditInfo(ui.tr("Add return", "添加返回轨")));
    const auto made = ui.ask("track_add", {{"type", "return"}, {"name", name}, {"sound", sound}});
    if (made.ok()) ui.run("send_set", {{"track", track_.str()}, {"to", made->data.value("track", std::string())}});
    ui.doc().endGroup();
    // The work goes on here, not on the new track.
    ui.editor().track = selected;
    ui.editor().notify();
}

void SendBank::showAll() {
    if (ui.overlay == nullptr || more_ == nullptr) return;
    ui.overlay->showPopup(std::make_unique<AllSends>(ui, track_), *more_, more_->area());
}

// ----------------------------------------------------------------------------------------- layout
void SendBank::resized() {
    if (getWidth() <= 0 || !track_) return;
    const int n = static_cast<int>(cells_.size());
    const Grid g = gridFor(n, getWidth(), showsAll_);
    const auto place = [&](juce::Component& c, int index) {
        const int column = index % g.columns, x0 = column * getWidth() / g.columns, x1 = (column + 1) * getWidth() / g.columns;
        c.setBounds(x0, index / g.columns * g.rowHeight, x1 - x0, g.rowHeight - 2);
    };
    const int shown = n <= g.places ? n : g.places - 1;
    for (int i = 0; i < n; ++i) {
        const Cell& cell = *cells_[static_cast<std::size_t>(i)];
        if (cell.knob == nullptr) continue;
        cell.knob->radius = g.radius;
        cell.knob->setVisible(i < shown);
        if (i >= shown) continue;
        place(*cell.knob, i);
        cell.knob->label = Caption(cutTo(ui.gfx.text, cell.name, static_cast<float>(cell.knob->getWidth()) - 1.0f));
    }
    if (shown < n && more_ == nullptr) {
        more_ = std::make_unique<MoreSends>(ui);
        more_->id = "mixer." + track_.str() + ".more_sends";
        more_->setTip({"All sends", "全部发送"});
        static_cast<MoreSends&>(*more_).onPress = [this] { showAll(); };
        addChildComponent(*more_);
    }
    if (more_ != nullptr) {
        more_->setVisible(shown < n);
        static_cast<MoreSends&>(*more_).setCount(n - shown);
        place(*more_, g.places - 1);
    }
    if (n == 0 && first_ == nullptr) {
        first_ = std::make_unique<Button>(ui, Caption{"Send", "发送"}, "plus", Button::Look::flat);
        first_->id = "mixer." + track_.str() + ".add_send";
        first_->font = gfx::fonts::tiny;
        first_->iconSize = 9.0f;
        first_->setTip({"Send this track to a new reverb or delay", "新建混响或延迟，并把这条轨道送过去"});
        first_->onClick = [this] {
            if (ui.overlay == nullptr) return;
            // The menu may outlive this strip.
            const juce::Component::SafePointer<SendBank> self(this);
            const auto choice = [&](const char* sound, const char* name, const char* zh) {
                return item(ui.tr(name, zh), "arrow-elbow-down-right", [self, sound = std::string(sound), title = std::string(ui.tr(name, zh))] { if (self != nullptr) self->addReturn(sound, title); });
            };
            ui.overlay->showMenu({choice("reverb", "Reverb", "混响"), choice("delay", "Delay", "延迟")}, *first_, first_->area());
        };
        addChildComponent(*first_);
    }
    if (first_ != nullptr) {
        first_->setVisible(n == 0);
        first_->setBounds(0, 0, getWidth(), kButtonRow - 3);
    }
}

void SendBank::drawOver(Canvas& c) {
    // What an AI proposes: a mark on the ring.
    for (const auto& cell : cells_) {
        if (!cell->proposed || cell->knob == nullptr || !cell->knob->isVisible()) continue;
        const SendKnob& k = *cell->knob;
        const float r = k.radius, x = static_cast<float>(k.getX()) + static_cast<float>(k.getWidth()) / 2.0f;
        const float y = static_cast<float>(k.getY()) + std::max(r + 0.5f, (static_cast<float>(k.getHeight()) - 14.0f) / 2.0f);
        const float angle = (-135.0f + 270.0f * static_cast<float>(k.spec().toNormal(*cell->proposed))) * std::numbers::pi_v<float> / 180.0f;
        const float sx = std::sin(angle), sy = -std::cos(angle);
        c.line(x + sx * (r - 3.5f), y + sy * (r - 3.5f), x + sx * (r + 2.5f), y + sy * (r + 2.5f), theme().ai, 2.2f);
    }
}

}  // namespace bitlody::ui::mixer
