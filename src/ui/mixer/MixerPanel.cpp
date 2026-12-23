#include "ui/mixer/MixerPanel.h"

#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/controls/Paint.h"
#include "ui/mixer/Levels.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

namespace fonts = gfx::fonts;

namespace {

constexpr int kRail = 26;                        // the numbers of the scale, left of the strips
constexpr int kTop = 6, kBottom = 11;            // the scroll bar lives in the lower margin
constexpr int kLevelRoom = 5;                    // above the strips, for every level of groups
constexpr int kMasterGap = 9;
constexpr float kMargin = 4.0f, kGroupPad = 4.0f, kReturnGap = 13.0f, kStack = 6.0f, kAddWidth = 34.0f, kLeastAdd = 20.0f;

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

bool isGroup(const Track& t) noexcept { return t.type == TrackType::group; }
bool isReturn(const Track& t) noexcept { return t.type == TrackType::fxReturn; }

template <class T>
bool has(const std::vector<T>& list, const T& value) { return std::find(list.begin(), list.end(), value) != list.end(); }

const char* nameOf(MixerPanel::Width width) noexcept {
    switch (width) {
        case MixerPanel::Width::narrow: return "narrow";
        case MixerPanel::Width::normal: return "normal";
        case MixerPanel::Width::wide: return "wide";
        case MixerPanel::Width::automatic: break;
    }
    return "auto";
}

}  // namespace

// ------------------------------------------------------------------------------------- small views
// The part of the panel in which the strips scroll.
class MixerPanel::Lane final : public View {
public:
    explicit Lane(MixerPanel& panel) : View(panel.ui), panel_(panel) {}
    void draw(Canvas& c) override { panel_.drawTrays(c); }
    void drawOver(Canvas& c) override {
        // Strips fade into the panel where there are more of them.
        const auto before = clamp01(static_cast<float>(panel_.scroller_.position() / 20.0)), after = clamp01(static_cast<float>((panel_.scroller_.limit() - panel_.scroller_.position()) / 20.0));
        const Color solid = theme().panel.fade(0.92f), clear = theme().panel.withAlpha(0.0f);
        if (before > 0.0f) c.gradient({0.0f, 0.0f, 14.0f, area().h}, solid.fade(before), clear, true);
        if (after > 0.0f) c.gradient({area().w - 14.0f, 0.0f, 14.0f, area().h}, clear, solid.fade(after), true);
    }
    void mouseDown(const juce::MouseEvent& e) override { panel_.mouseDown(e.getEventRelativeTo(&panel_)); }
    std::string hintText() override { return panel_.hintText(); }

private:
    MixerPanel& panel_;
};

// The place behind the last strip: a click or a drop makes a new track.
class MixerPanel::AddStrip final : public Control {
public:
    explicit AddStrip(MixerPanel& panel) : Control(panel.ui), panel_(panel) {
        id = "mixer.add_track";
        focusable = false;
        setTip({"Add a track", "添加轨道"});
    }
    std::string hintText() override { return ui.tr("Click to add a track, or drop a sound or a file here", "点击添加轨道，也可以把声音或文件拖到这里"); }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const float lit = std::max(hover(), panel_.dropping_ ? 1.0f : 0.0f);
        const RectF r = area().inset(press() * 0.8f);
        c.box(r, t.panelHeader.fade(0.35f + 0.65f * lit), t.panelRadius);
        c.outline(r, (panel_.dropping_ ? t.accent : t.textFaint).fade(0.25f + 0.45f * lit), t.panelRadius);
        c.iconIn("plus", r, 14.0f, t.textFaint.mix(panel_.dropping_ ? t.accent : t.text, lit));
        drawRipple(c, r, t.panelRadius, t.text.fade(0.5f));
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        sink(mouseX(e), mouseY(e));
        if (ui.overlay != nullptr) ui.overlay->showMenu(addTrackMenu(ui), *this, {0.0f, 0.0f, area().w, std::min(area().h, 40.0f)});
    }
    void mouseUp(const juce::MouseEvent&) override { rise(); }

private:
    MixerPanel& panel_;
};

// A track that an AI proposes: how its strip would look, in the colour of the AI. It cannot be touched.
class MixerPanel::GhostStrip final : public View {
public:
    explicit GhostStrip(MixerPanel& panel) : View(panel.ui), panel_(panel) { setInterceptsMouseClicks(true, false); }
    void show(std::shared_ptr<const Track> track) {
        if (track_ == track) return;
        track_ = std::move(track);
        id = "mixer." + track_->id.str() + ".ghost";
        names_.clear();
        requestFrame();
    }
    std::string hintText() override { return track_->name + ui.tr(" · proposed by the AI", " · AI 建议新增的轨道"); }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const StripLayout& l = panel_.layout_;
        const RectF r{0.0f, 0.0f, static_cast<float>(l.width), static_cast<float>(l.height)};
        c.setDissolve(1.0f - appear_.easeOut());
        c.box(r, t.ai.withAlpha(0.10f), t.panelRadius);
        gfx::BoxStyle cap;
        cap.fill = t.ai.withAlpha(0.45f);
        cap.radius = t.panelRadius;
        cap.corners = gfx::topCorners;
        c.box({0.0f, 0.0f, r.w, static_cast<float>(StripLayout::kHeader)}, cap);
        if (names_.empty() || chinese_ != ui.chinese) {
            chinese_ = ui.chinese;
            names_.clear();
            names_.push_back(ui.gfx.text.elide({gfx::Face::bold, 11.0f}, track_->name, r.w - 8.0f));
            for (const auto& d : track_->devices) names_.push_back(ui.gfx.text.elide(fonts::tiny, deviceName(ui, *d), r.w - 2.0f * static_cast<float>(l.inset) - 10.0f));
        }
        c.text({gfx::Face::bold, 11.0f}, r.cx(), 14.0f, names_.front(), t.text, Align::center);
        for (int i = 0; i < l.slotRows && i + 1 < static_cast<int>(names_.size()); ++i) {
            const RectF row{static_cast<float>(l.inset), static_cast<float>(l.slotsY + i * DeviceSlots::kPitch), r.w - 2.0f * static_cast<float>(l.inset), static_cast<float>(DeviceSlots::kRow)};
            c.outline(row, t.ai.withAlpha(0.6f), t.controlRadius);
            c.text(fonts::tiny, row.x + 5.0f, row.cy() + 3.4f, names_[static_cast<std::size_t>(i) + 1], t.ai);
        }
        const float x = static_cast<float>(l.faderX) + static_cast<float>(l.faderWidth) / 2.0f, y = yOfLevel(l, track_->volumeDb), bottom = yOfLevel(l, kSilenceDb);
        c.box({x - 2.5f, yOfLevel(l, kTopDb) - 3.0f, 5.0f, bottom - yOfLevel(l, kTopDb) + 6.0f}, t.ai.withAlpha(0.15f), 2.5f);
        const RectF handle{x - Fader::kHandleWidth / 2.0f, y - Fader::kHandleHeight / 2.0f, Fader::kHandleWidth, Fader::kHandleHeight};
        c.box(handle, t.ai.withAlpha(0.3f), t.controlRadius);
        c.outline(handle, t.ai, t.controlRadius, 1.2f);
        c.text(fonts::tiny, r.cx(), static_cast<float>(l.levelY) + 10.5f, "AI", t.ai, Align::center);
        c.outline(r, t.ai.withAlpha(0.9f), t.panelRadius, 1.4f);
        c.setDissolve(0.0f);
    }
    void tick(double dt) override {
        if (ui.reducedMotion) appear_.finish();
        else if (appear_.step(dt)) requestFrame();
    }

private:
    MixerPanel& panel_;
    std::shared_ptr<const Track> track_;
    std::vector<std::string> names_;             // cut to the width; the track first, then its devices
    bool chinese_ = true;                        // the language they are in
    Progress appear_{0.18f, false};
};

View* MixerPanel::Channel::view() const noexcept { return strip != nullptr ? static_cast<View*>(strip.get()) : shadow.get(); }

// ------------------------------------------------------------------------------------------ panel
MixerPanel::MixerPanel(UiContext& context)
    : View(context), lane_(std::make_unique<Lane>(*this)), add_(std::make_unique<AddStrip>(*this)), info_(context),
      empty_(context, "faders", {"No tracks yet", "还没有轨道"}, {"Every track gets a strip with its own effects, sends and fader", "每条轨道在这里都有自己的效果、发送和推子"}),
      options_(context, "sliders-horizontal", {"View", "显示选项"}, Button::Look::flat), tools_(context, *this) {
    id = "mixer";
    const auto& settings = ui.session.settings();
    const auto width = settings.get<std::string>("mixer.width", "auto");
    for (const Width w : {Width::narrow, Width::normal, Width::wide})
        if (width == nameOf(w)) width_ = w;
    const auto hidden = settings.get<std::vector<std::string>>("mixer.hidden", {});
    const auto shows = [&](const char* part) { return !has(hidden, std::string(part)); };
    parts_ = {shows("devices"), shows("sends"), shows("pan"), shows("output")};
    analysis_ = shows("analysis");

    addAndMakeVisible(*lane_);
    lane_->addAndMakeVisible(*add_);
    lane_->addChildComponent(empty_);
    empty_.setAction({"Add track", "添加轨道"}, "plus", [this] { if (ui.overlay != nullptr) ui.overlay->showMenu(addTrackMenu(ui), empty_, {empty_.area().cx() - 60.0f, empty_.area().cy(), 120.0f, 40.0f}); });
    song_ = ui.doc().snapshot();
    master_ = std::make_unique<Strip>(ui, *this, song_->master.share(), masterPeaks_);
    addAndMakeVisible(*master_);
    info_.level = [this] { return level(song_->master->id); };
    info_.peak = [this] { return masterPeaks_.highest; };
    info_.onReset = [this] { resetAllPeaks(); };
    addAndMakeVisible(info_);
    bar_.id = "mixer.scrollbar";
    addAndMakeVisible(bar_);
    options_.id = "mixer.options";
    options_.onClick = [this] { if (ui.overlay != nullptr) ui.overlay->showMenu(viewMenu(), options_, options_.area()); };
    addAndMakeVisible(options_);
    shownTrack_ = ui.editor().track;

    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff* diff) {
        stale_ = true;
        if (diff == nullptr) loaded_ = true;
        else if (change.kind == DocumentChange::Kind::undo || change.kind == DocumentChange::Kind::redo)
            for (const TrackId id : diff->tracksChanged)
                if (Strip* s = id == master_->track() ? master_.get() : strip(id)) s->flash();
        requestFrame();
    }));
    connections_.push_back(ui.watch->proposalChanged.connect([this] {
        stale_ = everything_ = true;
        requestFrame();
    }));
    connections_.push_back(ui.editor().changed.connect([this] { requestFrame(); }));
    connections_.push_back(ui.engine().deviceChanged.connect([this](DeviceId device) {
        for (const auto& ch : channels_)
            if (ch->strip != nullptr) ch->strip->refreshStatus(device);
        master_->refreshStatus(device);
        requestFrame();
    }));
    tools_.tick(0.0);                            // its buttons are right from the start, even before the first frame
}

MixerPanel::~MixerPanel() = default;

MixerPanel::Channel* MixerPanel::find(TrackId id) const {
    for (const auto& ch : channels_)
        if (ch->id == id) return ch.get();
    return nullptr;
}

Strip* MixerPanel::strip(TrackId track) const {
    if (track == master_->track()) return master_.get();
    const Channel* ch = find(track);
    return ch != nullptr ? ch->strip.get() : nullptr;
}

// ------------------------------------------------------------------------------ following the song
void MixerPanel::sync() {
    song_ = ui.doc().snapshot();
    const bool animated = !loaded_ && !ui.reducedMotion;
    const bool all = std::exchange(everything_, false) || loaded_;
    if (loaded_) {
        // Another song. Nothing of the old one stays, not even when its tracks have the same names inside.
        reorder_.reset();
        channels_.clear();
        leaving_.clear();
        masterPeaks_.reset();
        master_->meter().reset();
        info_.restart();
        scroller_.moveTo(0.0, false);
    }
    readChannels(*song_, ui.watch->proposed(), animated);
    updateLayout();
    layOut(animated);
    updateStrips(*song_, all, animated);
    updateAudible(*song_);
    loaded_ = stale_ = false;
}

void MixerPanel::readChannels(const Project& song, const Project* proposed, bool animated) {
    std::vector<std::unique_ptr<Channel>> old = std::move(channels_);
    channels_.clear();
    channels_.reserve(old.size() + 4);
    std::size_t next = 0;                        // most of the time the order is the same
    const auto take = [&](TrackId id, bool ghost) {
        for (std::size_t i = 0; i < old.size(); ++i) {
            const std::size_t at = (next + i) % old.size();
            if (old[at] == nullptr || old[at]->id != id || old[at]->ghost != ghost) continue;
            next = at + 1;
            return std::move(old[at]);
        }
        auto ch = std::make_unique<Channel>();
        ch->id = id;
        ch->ghost = ghost;
        if (animated) ch->born = ui.now;
        ch->width.snap(0.0f);
        ch->x.snap(-1.0f);                       // not placed yet
        return ch;
    };
    for (const auto& ref : song.tracks) {
        auto ch = take(ref->id, false);
        ch->track = ref.share();
        ch->proposed = nullptr;
        ch->removed = false;
        if (proposed != nullptr) {
            const int there = proposed->trackIndex(ref->id);
            ch->removed = there < 0;
            if (there >= 0 && ui.watch->isProposed(ref->id) && !proposed->tracks[static_cast<std::size_t>(there)].same(ref)) ch->proposed = proposed->tracks[static_cast<std::size_t>(there)].share();
        }
        channels_.push_back(std::move(ch));
    }
    if (proposed != nullptr) {
        // New tracks stand behind the one that comes before them in the proposal.
        for (std::size_t i = 0; i < proposed->tracks.size(); ++i) {
            const auto& ref = proposed->tracks[i];
            if (song.trackIndex(ref->id) >= 0) continue;
            auto ch = take(ref->id, true);
            ch->track = ref.share();
            auto at = channels_.begin();
            if (i > 0) {
                const TrackId before = proposed->tracks[i - 1]->id;
                at = std::find_if(channels_.begin(), channels_.end(), [&](const auto& c) { return c->id == before; });
                if (at != channels_.end()) ++at;
            }
            channels_.insert(at, std::move(ch));
        }
    }
    for (auto& ch : old)
        if (ch != nullptr) remove(std::move(ch), animated);

    groupLevels_ = 0;
    for (const auto& ptr : channels_) {
        Channel& ch = *ptr;
        ch.members = 0;
        const Channel* parent = ch.track->parent ? find(ch.track->parent) : nullptr;
        ch.depth = parent != nullptr ? parent->depth + 1 : 0;
        ch.hidden = parent != nullptr && (parent->hidden || parent->track->folded);
        groupLevels_ = std::max(groupLevels_, ch.depth);     // also for folded groups: folding must not move the faders
        for (TrackId up = ch.track->parent; up;) {
            Channel* group = find(up);
            if (group == nullptr) break;
            ++group->members;
            up = group->track->parent;
        }
    }
}

void MixerPanel::remove(std::unique_ptr<Channel> ch, bool animated) {
    if (reorder_ && has(reorder_->tracks, ch->id)) finishReorder(false);
    if (ch->strip == nullptr || !animated || !ch->strip->isVisible()) return;
    if (ui.particles != nullptr) ui.particles->crumble(ch->strip->areaIn(*ui.particles), theme().track(ch->track->color).base);
    // It falls apart where it stood. Nobody can click it any more.
    ch->strip->setInterceptsMouseClicks(false, false);
    ch->strip->toBack();
    leaving_.push_back({std::move(ch), Progress(0.18f, false)});
}

void MixerPanel::updateStrips(const Project& song, bool all, bool animated) {
    // Strips also tell about others: the names of returns and groups, and which returns can be reached (never in a circle).
    std::string shared;
    for (const auto& ch : channels_) {
        const Track& t = *ch->track;
        if (!isGroup(t) && !isReturn(t)) continue;
        shared += t.id.str() + t.name + "/" + std::to_string(t.color);
        if (isReturn(t))
            for (const Send& s : t.sends) shared += ">" + s.target.str();
        shared += ";";
    }
    if (shared != shared_) {
        shared_ = std::move(shared);
        all = true;
    }
    for (const auto& ptr : channels_) {
        Channel& ch = *ptr;
        if (ch.shadow != nullptr) ch.shadow->show(ch.track);
        if (ch.strip == nullptr) continue;
        if (all || ch.shown != ch.track.get() || ch.shownProposed != ch.proposed.get()) {
            ch.strip->setTrack(ch.track, song, ch.proposed.get(), animated);
            ch.shown = ch.track.get();
            ch.shownProposed = ch.proposed.get();
        }
        ch.strip->setRemoved(ch.removed);
        ch.strip->setMembers(ch.members);
    }
    const Project* proposed = ui.watch->proposed();
    const Track* master = proposed != nullptr && ui.watch->isProposed(song.master->id) ? &*proposed->master : nullptr;
    if (all || &master_->song() != &*song.master || master != nullptr) master_->setTrack(song.master.share(), song, master, animated);
}

void MixerPanel::updateAudible(const Project& song) {
    muted_ = static_cast<int>(std::count_if(song.tracks.begin(), song.tracks.end(), [](const auto& t) { return t->mute; }));
    soloed_ = static_cast<int>(std::count_if(song.tracks.begin(), song.tracks.end(), [](const auto& t) { return t->solo; }));
    const bool solos = song.anySolo();
    // As the engine does it: a solo spreads to the members of a group, and while there is one, groups and returns stay open.
    for (const auto& ptr : channels_) {
        Channel& ch = *ptr;
        const Channel* parent = ch.track->parent ? find(ch.track->parent) : nullptr;
        ch.soloed = ch.track->solo || (parent != nullptr && parent->soloed);
        ch.audible = !ch.track->mute && (parent == nullptr || !parent->silenced) && (!solos || ch.soloed || isReturn(*ch.track));
        ch.silenced = ch.track->mute || (parent != nullptr && parent->silenced);
    }
    // A group sounds when one of its members does.
    if (solos)
        for (auto it = channels_.rbegin(); it != channels_.rend(); ++it)
            if ((*it)->audible && (*it)->track->parent)
                if (Channel* parent = find((*it)->track->parent); parent != nullptr && !parent->silenced) parent->audible = true;
    for (const auto& ch : channels_)
        if (ch->strip != nullptr) ch->strip->setAudible(ch->audible);
    master_->setCounts(muted_, soloed_);
}

Strip& MixerPanel::makeStrip(Channel& ch) {
    ch.strip = std::make_unique<Strip>(ui, *this, ch.track, ch.peaks);
    lane_->addAndMakeVisible(*ch.strip);
    ch.strip->setLayout(layout_);
    ch.strip->setTrack(ch.track, *song_, ch.proposed.get(), false);
    ch.strip->setRemoved(ch.removed);
    ch.strip->setMembers(ch.members);
    ch.strip->setAudible(ch.audible);
    ch.shown = ch.track.get();
    ch.shownProposed = ch.proposed.get();
    return *ch.strip;
}

// ----------------------------------------------------------------------------------------- layout
void MixerPanel::updateLayout() {
    if (getWidth() <= 0) return;
    const int returns = static_cast<int>(std::count_if(channels_.begin(), channels_.end(), [](const auto& ch) { return !ch->ghost && isReturn(*ch->track); }));
    const bool wideMaster = getWidth() >= 460, info = analysis_ && getWidth() >= 620;
    StripNeeds needs;
    needs.height = std::max(150, getHeight() - kTop - kBottom - groupLevels_ * kLevelRoom);
    needs.returns = returns;
    needs.parts = parts_;

    const int masterWidth = wideMaster ? 104 : widthOf(StripWidth::normal);
    const int side = kMasterGap + masterWidth + (info ? 6 + MasterInfo::kWidth : 0) + 8;
    const int laneWidth = std::max(40, getWidth() - kRail - side);
    StripWidth size = width_ == Width::narrow ? StripWidth::narrow : width_ == Width::wide ? StripWidth::wide : StripWidth::normal;
    if (width_ == Width::automatic) {
        // Wide while everything fits. Narrow only in a small window: names and devices should stay readable.
        const auto shown = static_cast<float>(std::count_if(channels_.begin(), channels_.end(), [](const auto& ch) { return !ch->hidden; }));
        if (shown * (static_cast<float>(widthOf(StripWidth::wide)) + kGap) + kReturnGap + kLeastAdd + 2.0f * kMargin <= static_cast<float>(laneWidth)) size = StripWidth::wide;
        else if (getWidth() < 620) size = StripWidth::narrow;
    }
    layout_ = layOutStrip(size, needs);
    const int top = kTop + groupLevels_ * kLevelRoom;
    lane_->setBounds(kRail, 0, laneWidth, getHeight());
    bar_.setBounds(kRail, getHeight() - ScrollBar::kThickness, laneWidth, ScrollBar::kThickness);
    options_.setBounds(3, top, kRail - 5, StripLayout::kHeader);
    int x = getWidth() - side + kMasterGap;
    master_->setLayout(masterLayout(layout_, wideMaster));
    master_->setBounds(x, top, masterWidth, layout_.height);
    x += masterWidth + 6;
    info_.setVisible(info);
    if (info) info_.setBounds(x, top, MasterInfo::kWidth, layout_.height);
    for (const auto& ch : channels_)
        if (ch->strip != nullptr) ch->strip->setLayout(layout_);
    empty_.setVisible(channels_.empty());
    empty_.setBounds(lane_->getLocalBounds());
    add_->setVisible(!channels_.empty());
}

// Walks along the strips and says where each of them belongs. While some are dragged, the others leave a gap where
// they would be dropped, and all places where that is possible are written down.
void MixerPanel::layOut(bool animated) {
    const float width = static_cast<float>(layout_.width);
    stops_.clear();
    open_.clear();
    float x = kMargin, lastRight = kMargin;
    bool returns = false;
    const auto moveTo = [&](Glide& g, float target) {
        if (animated) g.set(target);
        else g.snap(target);
    };
    // Between two strips there can be several places: at the end of a group, and behind it. They are told apart by
    // how far the strip in the hand is moved beyond the last one.
    float gap = 0.0f;                                        // once it has been left
    const auto stop = [&](TrackId before, TrackId parent, float beyond) {
        if (!reorder_) return;
        stops_.push_back({before, parent, x - gap + beyond * 0.4f * width});
        if (gap > 0.0f || !(reorder_->before == before && reorder_->parent == parent)) return;
        gap = blockWidth_;
        x += gap;
    };
    const auto closeGroups = [&](TrackId next, const Channel* until) {
        float beyond = 0.0f;
        while (!open_.empty() && open_.back() != until) {
            if (!reorder_ || !reorder_->returns) stop(next, open_.back()->id, beyond);
            beyond += 1.0f;
            x += kGroupPad;
            open_.pop_back();
        }
        return beyond;
    };
    for (const auto& ptr : channels_) {
        Channel& ch = *ptr;
        if (ch.dragged) continue;
        const Track& t = *ch.track;
        Channel* const parent = t.parent ? find(t.parent) : nullptr;
        if (ch.hidden) {
            // Behind its folded group, without any width.
            moveTo(ch.x, lastRight);
            moveTo(ch.width, 0.0f);
            continue;
        }
        const float beyond = closeGroups(ch.id, parent != nullptr && has(open_, parent) ? parent : nullptr);
        if (isReturn(t) && !returns) {
            returns = true;
            if (reorder_ && !reorder_->returns) stop(ch.id, {}, beyond);
            if (x > kMargin) x += kReturnGap;
        }
        if (!ch.ghost && reorder_ && reorder_->returns == isReturn(t)) stop(ch.id, t.parent, beyond);
        const bool expanded = isGroup(t) && !t.folded;
        if (expanded) x += kGroupPad;
        if (ch.x.target() < 0.0f) ch.x.snap(x);              // new: it grows where it stands
        moveTo(ch.x, x);
        moveTo(ch.width, width);
        lastRight = x + width;
        x = lastRight + kGap;
        if (isGroup(t) && t.folded && ch.members > 0) x += kStack;
        if (expanded) open_.push_back(&ch);
    }
    const float beyond = closeGroups({}, nullptr);
    if (reorder_ && (reorder_->returns || !returns)) stop({}, {}, beyond);
    moveTo(addX_, x);
    // The last pixels are worth more than a button of the usual size: nobody wants to scroll for them.
    const float left = static_cast<float>(lane_->getWidth()) - x - kMargin;
    addWidth_ = left >= kLeastAdd ? std::min(left, kAddWidth) : kAddWidth;
    scroller_.setExtent(channels_.empty() ? 0.0 : static_cast<double>(x + addWidth_ + kMargin), lane_->getWidth());
    requestFrame();
}

void MixerPanel::placeStrips() {
    const auto position = static_cast<float>(scroller_.position()), right = static_cast<float>(lane_->getWidth());
    const int top = kTop + groupLevels_ * kLevelRoom;
    // At rest everything sits on whole pixels.
    const auto place = [&](View& v, float x, float width) {
        const float left = std::round((x - position) * scale_) / scale_;
        const int whole = static_cast<int>(std::floor(left));
        v.slideX = left - static_cast<float>(whole);
        v.setBounds(whole, top, std::max(1, static_cast<int>(std::ceil(width - 0.01f))), layout_.height);
    };
    for (const auto& ptr : channels_) {
        Channel& ch = *ptr;
        const float x = ch.x - position, width = ch.width;
        const bool visible = width > 0.5f && (ch.dragged || (x + width > -8.0f && x < right + 8.0f));      // what is in the hand has to get its events
        if (visible && ch.view() == nullptr) {
            if (ch.ghost) {
                ch.shadow = std::make_unique<GhostStrip>(*this);
                ch.shadow->show(ch.track);
                lane_->addAndMakeVisible(*ch.shadow);
            } else {
                makeStrip(ch);
            }
        }
        View* v = ch.view();
        if (v == nullptr) continue;
        if (v->isVisible() != visible) v->setVisible(visible);
        if (!visible) continue;
        place(*v, ch.x, width);
        if (std::exchange(ch.born, -10.0) > ui.now - 1.0 && ch.strip != nullptr) {
            ch.strip->assemble();
            if (ui.particles == nullptr) continue;
            RectF whole = ch.strip->areaIn(*ui.particles);
            whole.w = static_cast<float>(layout_.width);     // it is still growing
            ui.particles->assemble(whole, theme().track(ch.track->color).base);
        }
    }
    for (auto& gone : leaving_) place(*gone.channel->strip, gone.channel->x, static_cast<float>(layout_.width));
    place(*add_, addX_, addWidth_);
}

void MixerPanel::resized() {
    updateLayout();
    if (getWidth() > 0) layOut(false);
    stale_ = true;
    requestFrame();
}

// ------------------------------------------------------------------------------------------- frame
void MixerPanel::tick(double dt) {
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        stale_ = everything_ = true;
    }
    if (stale_) sync();

    const bool playing = ui.engine().transport().playing;
    if (playing && !playing_) {
        for (const auto& ch : channels_) ch->peaks.forget();
        masterPeaks_.forget();
        info_.restart();
    }
    playing_ = playing;
    if (playing) requestFrame();
    notePeaks();

    // What was selected elsewhere comes into view.
    if (const TrackId selected = ui.editor().track; selected != shownTrack_) {
        shownTrack_ = selected;
        reveal(selected, true);
    }
    autoScroll(dt);
    if (ui.reducedMotion) scroller_.finish();
    if (scroller_.step(dt)) requestFrame();
    if (reorder_) updateReorder();
    const auto advance = [&](Glide& g) {
        if (ui.reducedMotion) g.snap(g.target());
        else if (g.step(dt)) requestFrame();
    };
    for (const auto& ch : channels_) {
        advance(ch->x);
        advance(ch->width);
    }
    advance(addX_);
    for (auto& gone : leaving_) {
        gone.progress.step(dt);
        gone.channel->strip->dissolve(gone.progress.easeOut());
        requestFrame();
    }
    leaving_.erase(std::remove_if(leaving_.begin(), leaving_.end(), [](const Leaving& gone) { return gone.progress.done(); }), leaving_.end());
    placeStrips();

    if (nudgeEnds_ > 0.0) {
        nudgeEnds_ -= dt;
        requestFrame();
        if (nudgeEnds_ <= 0.0) {
            ui.doc().endGesture();
            if (ui.overlay != nullptr) ui.overlay->hideValue();
        }
    }
    const bool loading = master_->isLoading() || std::any_of(channels_.begin(), channels_.end(), [](const auto& ch) { return ch->strip != nullptr && ch->strip->isVisible() && ch->strip->isLoading(); });
    if (loading != isTimerRunning()) {
        if (loading) startTimerHz(12);
        else stopTimer();
    }
}

void MixerPanel::notePeaks() {
    // The meters in view do it themselves.
    for (const auto& ch : channels_)
        if (!ch->ghost && (ch->strip == nullptr || !ch->strip->isVisible())) ch->peaks.note(level(ch->id));
}

void MixerPanel::drawTrays(Canvas& c) const {
    const Theme& t = theme();
    const auto position = static_cast<float>(scroller_.position());
    const float top = static_cast<float>(kTop + groupLevels_ * kLevelRoom), bottom = top + static_cast<float>(layout_.height);
    for (std::size_t i = 0; i < channels_.size(); ++i) {
        const Channel& ch = *channels_[i];
        const Track& track = *ch.track;
        // A little more room, and a line, where the returns begin.
        if (isReturn(track) && i > 0 && !isReturn(*channels_[i - 1]->track) && !ch.dragged) c.rect({std::round(ch.x - position - kReturnGap / 2.0f - kGap / 2.0f), top + 8.0f, 1.0f, static_cast<float>(layout_.height) - 16.0f}, t.lineSoft);
        if (!isGroup(track) || ch.members == 0 || ch.width < 1.0f) continue;
        const Color base = t.track(track.color).base;
        float right = ch.x + ch.width;
        int deepest = 0;
        for (std::size_t k = i + 1; k < channels_.size() && channels_[k]->depth > ch.depth; ++k) {
            right = std::max(right, channels_[k]->x + channels_[k]->width);
            if (!channels_[k]->hidden) deepest = std::max(deepest, channels_[k]->depth - ch.depth);
        }
        if (track.folded && right - ch.x - ch.width < 1.0f) {
            // A pile: there are more strips behind this one.
            for (const float off : {4.0f, 2.0f}) c.box({ch.x - position + off, top + off * 1.2f, ch.width, static_cast<float>(layout_.height) - off * 2.4f}, t.panelHeader.mix(base, 0.55f).darker(0.10f * off / 4.0f), t.panelRadius);
            continue;
        }
        const float over = static_cast<float>(deepest * kLevelRoom), side = kGroupPad;
        const RectF tray{ch.x - position - side, top - over, right - ch.x + 2.0f * side, bottom - top + over + 3.0f};
        gfx::BoxStyle s;
        s.fill = t.panel.mix(base, t.dark ? 0.20f : 0.28f);
        s.radius = t.panelRadius + side - 1.0f;
        s.border = base.withAlpha(0.7f);
        c.box(tray, s);
        // The bracket that holds them together.
        gfx::BoxStyle bracket;
        bracket.fill = base;
        bracket.radius = 2.0f;
        c.box({tray.x + 6.0f, tray.y, tray.w - 12.0f, 2.0f}, bracket);
    }
}

void MixerPanel::draw(Canvas& c) {
    scale_ = c.scale();
    const Theme& t = theme();
    gfx::BoxStyle s;
    s.fill = t.panel;
    s.radius = t.panelRadius;
    s.corners = gfx::bottomCorners;
    c.box(area(), s);
    const gfx::ScopedOffset down(c, 0.0f, static_cast<float>(kTop + groupLevels_ * kLevelRoom));
    drawScaleNumbers(c, t, layout_, static_cast<float>(kRail) - 6.0f);
    const float x = static_cast<float>(master_->getX()) - static_cast<float>(kMasterGap) / 2.0f - 1.0f;
    c.rect({std::round(x), 6.0f, 1.0f, static_cast<float>(layout_.height) - 12.0f}, t.lineSoft);
}

}  // namespace bitlody::ui::mixer
