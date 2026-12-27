#include "ui/mixer/Strip.h"

#include "ui/Overlay.h"
#include "ui/SongWatch.h"
#include "ui/controls/Paint.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

namespace fonts = gfx::fonts;

namespace {

constexpr gfx::Font kNameFont{gfx::Face::bold, 11.0f};
constexpr float kFoldWidth = 17.0f;
constexpr int kMarks[] = {12, 6, 0, -6, -12, -18, -24, -36, -48, -60};

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

bool canRecord(const Track& t) noexcept { return t.type == TrackType::instrument || t.type == TrackType::audio; }

}  // namespace

float yOfLevel(const StripLayout& l, double db) noexcept {
    return static_cast<float>(l.faderY) + Fader::kHandleHeight / 2.0f + (static_cast<float>(l.faderHeight) - Fader::kHandleHeight) * (1.0f - placeOfDb(db));
}

void drawScaleNumbers(Canvas& c, const Theme& t, const StripLayout& l, float right) {
    static constexpr const char* kTexts[] = {"12", "6", "0", "6", "12", "18", "24", "36", "48", "60"};
    const float zero = yOfLevel(l, 0.0), middle = gfx::TextEngine::capHeight(fonts::tiny) / 2.0f;
    float last = -100.0f;
    for (std::size_t i = 0; i < std::size(kMarks); ++i) {
        const float y = yOfLevel(l, kMarks[i]);
        // The marks get closer towards the bottom: not every one has room for its number.
        if (kMarks[i] != 0 && (y - last < 10.0f || std::abs(y - zero) < 10.0f)) continue;
        last = y;
        c.text(fonts::tiny, right, y + middle, kTexts[i], kMarks[i] == 0 ? t.textDim : t.textFaint, Align::right);
    }
}

// ----------------------------------------------------------------------------------------- header
StripHeader::StripHeader(UiContext& context, Strip& strip) : Control(context), strip_(strip) { focusable = false; }

bool StripHeader::onFold(float x) const noexcept { return strip_.song().type == TrackType::group && x >= area().w - kFoldWidth; }

void StripHeader::tick(double dt) {
    Control::tick(dt);
    const Track& t = strip_.song();
    const bool group = t.type == TrackType::group;
    const float room = area().w - 8.0f - (group ? kFoldWidth - 5.0f : 0.0f) - (t.locked ? 11.0f : 0.0f);
    if (room_ == room && name_ == strip_.name()) return;
    // The icon is only for those whose name leaves room for it.
    room_ = room;
    name_ = strip_.name();
    const float wish = strip_.isMaster() ? ui.gfx.text.measure(kNameFont, name_) : ui.gfx.text.measureAsIs(kNameFont, name_);
    iconFits_ = wish + 15.0f <= room;
    shownName_ = wish > room ? ui.gfx.text.elide(kNameFont, name_, room, !strip_.isMaster()) : name_;
    textWidth_ = std::min(wish, strip_.isMaster() ? ui.gfx.text.measure(kNameFont, shownName_) : ui.gfx.text.measureAsIs(kNameFont, shownName_));
    tooltip = wish > room ? name_ : std::string();
    requestFrame();
}

void StripHeader::draw(Canvas& c) {
    const Theme& t = theme();
    const Track& track = strip_.song();
    const TrackColors& col = t.track(track.color);
    const RectF r = area();
    const float h = hover();
    gfx::BoxStyle cap;
    const Color base = col.base.mix(strip_.isSelected() ? t.raised : t.panelHeader, 0.55f * strip_.dim_).lighter(0.10f * h).darker(0.06f * clamp01(press()));
    cap.fill = base.lighter(0.05f);
    cap.fillBottom = base.darker(0.03f);
    cap.radius = t.panelRadius;
    cap.corners = gfx::topCorners;
    cap.highlight = t.highlight.fade(t.dark ? 1.4f : 0.5f);
    c.box(r, cap);
    drawRipple(c, r, t.panelRadius, Color(255, 255, 255).withAlpha(0.35f));

    const bool group = track.type == TrackType::group;
    const Color ink = paint::onFill(t, base).fade(1.0f - 0.25f * strip_.dim_);
    RectF names{4.0f, 0.0f, room_, r.h};
    if (track.locked) c.icon("lock-simple", names.right() + 1.0f, r.cy() - 4.5f, 9.0f, ink.fade(0.75f));
    float x = names.cx() - (textWidth_ + (iconFits_ ? 15.0f : 0.0f)) / 2.0f;
    if (iconFits_) {
        c.icon(trackIcon(track), x, r.cy() - 6.0f, 12.0f, ink.fade(0.85f));
        x += 15.0f;
    }
    const gfx::ScopedVerbatim literal(c, !strip_.isMaster());
    c.text(kNameFont, x, r.cy() + gfx::TextEngine::capHeight(kNameFont) / 2.0f, shownName_, ink);
    if (group) c.iconIn(track.folded ? "caret-double-right" : "caret-double-left", {r.right() - kFoldWidth, 0.0f, kFoldWidth - 2.0f, r.h}, 10.0f, ink.fade(overFold_ ? 1.0f : 0.65f));
}

void StripHeader::resized() {
    room_ = -1.0f;
    if (editor_ != nullptr) editor_->setBounds(getLocalBounds().reduced(1, 0));
}

void StripHeader::mouseMove(const juce::MouseEvent& e) {
    const bool over = onFold(mouseX(e));
    if (over == overFold_) return;
    overFold_ = over;
    requestFrame();
}

void StripHeader::mouseExit(const juce::MouseEvent& e) {
    overFold_ = false;
    Control::mouseExit(e);
}

void StripHeader::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    const Track& t = strip_.song();
    if (onFold(mouseX(e))) {
        rise();
        ui.run("track_view", {{"track", t.id.str()}, {"folded", !t.folded}});
        return;
    }
    if (e.getNumberOfClicks() == 2) {
        rise();
        if (!strip_.isMaster()) rename();
        return;
    }
    held_ = true;
    pressMods_ = e.mods;
    drag_.begin(e);
    // One of several selected strips: they may be dragged together, so the click counts when the button is let go.
    if (e.mods.isAnyModifierKeyDown() || !strip_.isSelected()) strip_.host_.clicked(t.id, e.mods);
}

void StripHeader::mouseDrag(const juce::MouseEvent& e) {
    if (!held_ || strip_.isMaster()) return;
    if (e.mods.isRightButtonDown() && e.mods.isLeftButtonDown() && cancelDrag()) return;
    drag_.update(e);
    if (drag_.dragging()) strip_.host_.headerDragged(strip_, e);
}

bool StripHeader::cancelDrag() {
    if (!held_ || !drag_.dragging()) return false;
    held_ = false;                               // the button is still down, but it holds nothing any more
    drag_.cancel();
    rise();
    strip_.host_.headerReleased(strip_, false);
    return true;
}

void StripHeader::mouseUp(const juce::MouseEvent& e) {
    if (!std::exchange(held_, false)) return;
    rise();
    const bool dragged = drag_.finish(e);
    if (dragged && !strip_.isMaster()) strip_.host_.headerReleased(strip_, true);
    else if (!pressMods_.isAnyModifierKeyDown() && ui.editor().selectedTracks().size() > 1) strip_.host_.clicked(strip_.track(), {});
}

void StripHeader::rename() {
    if (editor_ == nullptr) {
        editor_ = std::make_unique<TextField>(ui);
        editor_->font = kNameFont;
        editor_->setAlign(Align::center);
        editor_->focusable = false;
        const juce::Component::SafePointer<StripHeader> self(this);
        editor_->onCommit = [self](const std::string& text) {
            if (self == nullptr) return;
            const auto first = text.find_first_not_of(" \t");
            const std::string name = first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t") - first + 1);
            if (!name.empty() && name != self->strip_.name()) self->ui.run("track_set", {{"track", self->strip_.track().str()}, {"name", name}});
            if (self != nullptr) self->editor_->setVisible(false);
        };
        editor_->onCancel = [self] { if (self != nullptr) self->editor_->setVisible(false); };
        addChildComponent(*editor_);
    }
    editor_->id = id + ".entry";
    editor_->setText(strip_.name());
    editor_->setVisible(true);
    resized();
    editor_->startTyping(true);
}

std::string StripHeader::hintText() {
    const Track& t = strip_.song();
    if (overFold_) return name_ + (t.folded ? ui.tr(" · Click to show the tracks in the group", " · 点击展开编组") : ui.tr(" · Click to fold the group", " · 点击折叠编组"));
    if (strip_.isMaster()) return name_ + ui.tr(" · Everything goes through here on its way to the audio device", " · 所有声音都从这里送到声卡");
    std::string text = name_ + "  " + trackKind(ui, t);
    if (t.locked) text += ui.tr(" · locked for the AI", " · 已锁定，AI 不能改");
    return text + ui.tr(" · Drag to reorder · Double-click renames · Right-click for more", " · 拖动换位 · 双击改名 · 右键更多操作");
}

// ----------------------------------------------------------------------------------------- output
void OutputButton::show(std::string name, std::optional<int> color) {
    if (name == name_ && color == color_) return;
    name_ = std::move(name);
    color_ = color;
    width_ = -1.0f;
    requestFrame();
}

void OutputButton::draw(Canvas& c) {
    const Theme& t = theme();
    const float h = onPress ? hover() : 0.0f;
    const RectF r = area().inset(press() * 0.7f, press() * 0.4f);
    if (h > 0.01f) c.box(r, t.raised.mix(t.raisedHover, 0.5f).fade(h), t.controlRadius);
    const float x = 6.0f, room = r.w - x - 12.0f;
    if (width_ != room) {
        width_ = room;
        shown_ = cutTo(ui.gfx.text, name_, room);
    }
    const Color ink = t.textFaint.mix(t.text, 0.75f * h);
    const float base = r.cy() + gfx::TextEngine::capHeight(fonts::tiny) / 2.0f, text = c.measure(fonts::tiny, shown_), left = std::max(2.0f, r.cx() - (text + 12.0f) / 2.0f);
    if (color_) c.circle(left + 4.0f, r.cy(), 2.4f, t.track(*color_).base);
    else c.icon("arrow-right", left - 1.0f, r.cy() - 4.5f, 9.0f, ink);
    c.text(fonts::tiny, left + 11.0f, base, shown_, ink);
    drawRipple(c, r, t.controlRadius, t.text.fade(0.5f));
}

void OutputButton::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e) || !onPress) return;
    sink(mouseX(e), mouseY(e));
    fire(onPress);
}

void OutputButton::mouseUp(const juce::MouseEvent&) { rise(); }

std::string OutputButton::hintText() {
    return ui.tr("Output: ", "输出：") + name_ + (onPress ? ui.tr(" · Click to send it somewhere else", " · 点击更改去向") : ui.tr(" · Returns always play into the master", " · 返回轨总是进入主输出"));
}

// ------------------------------------------------------------------------------------ all of a kind
void CountPill::setCount(int count) {
    if (count_ == count) return;
    count_ = count;
    text_ = count > 0 ? letter_ + " " + std::to_string(count) : letter_;
    requestFrame();
}

void CountPill::tick(double dt) {
    Control::tick(dt);
    lit_.set(count_ > 0 ? 1.0f : 0.0f);
    animate(lit_, dt);
}

void CountPill::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e) || count_ == 0) return;
    sink(mouseX(e), mouseY(e));
    fire(onPress);
}

void CountPill::draw(Canvas& c) {
    const Theme& t = theme();
    const float lit = clamp01(lit_), h = hover() * lit;
    const RectF r{0.0f, area().cy() - 8.5f, area().w, 17.0f}, f = r.inset(press() * 0.9f);
    const Color on = tint_.in(t).lighter(0.10f * h);
    const float radius = paint::radius(t, r.h);
    // Nothing to end: just a faint place, so that nobody takes it for a mute button of the master.
    c.box(f, t.inset.fade(0.45f).mix(on, lit), radius);
    drawRipple(c, f, radius, t.text);
    c.textIn({gfx::Face::bold, 10.0f}, r, text_, t.textFaint.fade(0.6f).mix(paint::onFill(t, on), lit), Align::center);
}

// ------------------------------------------------------------------------------------------ strip
Strip::Strip(UiContext& context, StripHost& host, std::shared_ptr<const Track> track, PeakMemory& peaks)
    : View(context), host_(host), id_(track->id), track_(std::move(track)), header_(context, *this), slots_(context), sends_(context), pan_(context), fader_(context), meter_(context, peaks), level_(context),
      mute_(context, "M", &Theme::mute, {"Mute", "静音"}), solo_(context, "S", &Theme::solo, {"Solo", "独奏"}), arm_(context, "R", &Theme::record, {"Arm for recording", "待录"}), output_(context),
      panParam_(pan_, id_, ParamRef{{}, "pan"}), faderParam_(fader_, id_, ParamRef{{}, "volume"}), levelParam_(level_, id_, ParamRef{{}, "volume"}) {
    const std::string prefix = isMaster() ? "mixer.master" : "mixer." + id_.str();
    id = prefix;
    header_.id = prefix + ".name";
    pan_.id = prefix + ".pan";
    fader_.id = prefix + ".volume";
    meter_.id = prefix + ".meter";
    level_.id = prefix + ".level";
    output_.id = prefix + ".output";

    const auto press = [this](juce::ModifierKeys) { host_.pressed(id_); };
    const auto who = [this] { return name(); };
    pan_.onPress = fader_.onPress = level_.onPress = sends_.onPress = press;
    pan_.owner = fader_.owner = level_.owner = meter_.owner = sends_.owner = who;
    panParam_.partners = [this] { return pan_.movesAlone() ? std::vector<TrackId>() : host_.meant(id_); };
    faderParam_.partners = [this] { return fader_.movesAlone() ? std::vector<TrackId>() : host_.meant(id_); };
    levelParam_.partners = [this] { return level_.movesAlone() ? std::vector<TrackId>() : host_.meant(id_); };
    sends_.partners = [this] { return host_.meant(id_); };
    pan_.groupDrags([this] { return paramLabel("Pan", "声像"); });
    fader_.groupDrags([this] { return paramLabel("Volume", "音量"); });
    level_.groupDrags([this] { return paramLabel("Volume", "音量"); });

    slots_.onPress = [this] { host_.pressed(id_); };
    slots_.onOpen = [this](DeviceId device) { host_.openDevice(id_, device); };
    meter_.source = [this] { return host_.level(id_); };
    meter_.onResetAll = [this] { host_.resetAllPeaks(); };
    meter_.isOutput = isMaster();
    // Knobs and devices have menus of their own; everywhere else it is that of the track.
    for (Control* c : std::initializer_list<Control*>{&header_, &meter_, &mute_, &solo_, &arm_, &output_}) c->onMenu = [this, c](float x, float y) { host_.showMenu(id_, *c, x, y); };

    for (View* v : std::initializer_list<View*>{&header_, &slots_, &sends_, &pan_, &fader_, &meter_, &level_, &mute_, &solo_, &arm_, &output_}) addChildComponent(*v);
    for (View* v : std::initializer_list<View*>{&header_, &fader_, &meter_, &level_}) v->setVisible(true);
    if (isMaster()) connectMaster();
    else connectTrack();
}

void Strip::connectMaster() {
    muted_ = std::make_unique<CountPill>(ui, "M", &Theme::mute);
    soloed_ = std::make_unique<CountPill>(ui, "S", &Theme::solo);
    muted_->id = "mixer.master.mute";
    soloed_->id = "mixer.master.solo";
    muted_->none = {"No track is muted", "没有静音的轨道"};
    soloed_->none = {"No track is soloed", "没有独奏的轨道"};
    muted_->some = {" muted · Click to hear all of them again", " 条轨道已静音 · 点击全部取消"};
    soloed_->some = {" soloed · Click to end all solos", " 条轨道在独奏 · 点击全部取消"};
    muted_->onPress = [this] { ui.run("track_unmute_all"); };
    soloed_->onPress = [this] { ui.run("track_unsolo_all"); };
    addAndMakeVisible(*muted_);
    addAndMakeVisible(*soloed_);
    output_.onPress = [this] { ui.window.showSettings("audio"); };
}

void Strip::connectTrack() {
    mute_.id = id + ".mute";
    solo_.id = id + ".solo";
    arm_.id = id + ".arm";
    const std::string more = "\n" + shortcutText("ctrl") + "+";
    mute_.setTip({"Mute" + more + "click: only this one", "静音" + more + "点击：只静音这一条"});
    solo_.setTip({"Solo" + more + "click: only this one", "独奏" + more + "点击：只独奏这一条"});
    arm_.setTip({"Arm for recording" + more + "click: only this one", "待录" + more + "点击：只录这一条"});
    mute_.onToggle = [this](bool on) { host_.toggle(StripHost::Switch::mute, id_, on, mute_.clickMods); };
    solo_.onToggle = [this](bool on) { host_.toggle(StripHost::Switch::solo, id_, on, solo_.clickMods); };
    arm_.onToggle = [this](bool on) { host_.toggle(StripHost::Switch::arm, id_, on, arm_.clickMods); };
    if (track_->type != TrackType::fxReturn) output_.onPress = [this] { host_.showOutputs(id_, output_); };
    mute_.setVisible(true);
    solo_.setVisible(true);
    arm_.setVisible(canRecord(*track_));
}

std::string Strip::paramLabel(const char* what, const char* zh) const {
    const auto count = host_.meant(id_).size();
    return std::string(ui.tr(what, zh)) + ui.tr(" of ", "：") + (count > 1 ? std::to_string(count) + ui.tr(" tracks", " 条轨道") : name());
}

void Strip::setTrack(std::shared_ptr<const Track> track, const Project& project, const Track* proposed, bool animated) {
    track_ = std::move(track);
    const Track& t = *track_;
    slots_.setTrack(t, proposed, animated);
    if (!isMaster()) sends_.setTrack(project, t, proposed);
    const Tint tint = Tint::track(t.color);
    pan_.tint = fader_.tint = tint;
    if (!isMaster()) {
        mute_.setOn(t.mute);
        solo_.setOn(t.solo);
        arm_.setOn(t.armed);
        const Track* group = t.parent ? project.findTrack(t.parent) : nullptr;
        if (group != nullptr) output_.show(group->name, group->color);
        else output_.show(ui.tr("Master", "主输出"), std::nullopt);
    } else {
        master_ = t.name.empty() || t.name == "Master" ? std::string(ui.tr("Master", "主输出")) : t.name;
        output_.show(ui.tr("Audio device", "声卡"), std::nullopt);
    }
    proposed_ = {};                              // setRemoved() comes behind this
    if (proposed != nullptr) {
        proposed_.any = true;
        if (proposed->volumeDb != t.volumeDb) proposed_.volume = proposed->volumeDb;
        if (proposed->pan != t.pan) proposed_.pan = proposed->pan;
        proposed_.mute = proposed->mute != t.mute;
        proposed_.solo = proposed->solo != t.solo;
    }
    panParam_.update();
    faderParam_.update();
    levelParam_.update();
    sends_.update();
    requestFrame();
}

void Strip::setCounts(int muted, int soloed) {
    if (muted_ != nullptr) muted_->setCount(muted);
    if (soloed_ != nullptr) soloed_->setCount(soloed);
}

void Strip::setLayout(const StripLayout& layout) {
    if (placed_ && layout == layout_) return;
    layout_ = layout;
    placed_ = true;
    placeParts();
    requestFrame();
}

void Strip::placeParts() {
    const StripLayout& l = layout_;
    const int x = l.inset, w = l.contentWidth();
    header_.setBounds(0, 0, l.width, StripLayout::kHeader);
    slots_.setVisible(l.slotRows > 0);
    slots_.setRows(l.slotRows);
    slots_.setBounds(x, l.slotsY, w, l.slotRows * DeviceSlots::kPitch + DeviceSlots::kAddBar);
    sends_.setVisible(l.sendsHeight > 0 && !isMaster());
    sends_.setBounds(x, l.sendsY, w, l.sendsHeight);
    pan_.setVisible(l.panY >= 0);
    pan_.setBounds(x + 2, l.panY, w - 4, StripLayout::kPan);
    fader_.setBounds(l.faderX, l.faderY, l.faderWidth, l.faderHeight);
    const int meter = l.faderX + l.faderWidth;
    meter_.setBounds(meter, l.faderY, l.width - meter, l.faderHeight);
    meter_.barsX = static_cast<float>(l.meterX - meter);
    meter_.barWidth = static_cast<float>(l.barWidth);
    meter_.barGap = static_cast<float>(l.barGap);
    level_.setCompact(l.size == StripWidth::narrow);
    level_.setBounds(std::max(2, l.width / 2 - 28), l.levelY, std::min(56, l.width - 4), StripLayout::kLevel);

    const int pills = arm_.isVisible() ? 3 : 2, gap = l.size == StripWidth::narrow ? 1 : 2, each = (w - gap * (pills - 1)) / pills;
    int at = (l.width - each * pills - gap * (pills - 1)) / 2;
    const auto place = [&](View& pill) {
        pill.setBounds(at, l.pillsY, each, StripLayout::kPills);
        at += each + gap;
    };
    if (isMaster()) {
        place(*muted_);
        place(*soloed_);
    } else {
        for (TogglePill* pill : {&mute_, &solo_, &arm_}) {
            pill->faceHeight = 17.0f;
            place(*pill);
        }
    }
    output_.setVisible(l.outputY >= 0);
    output_.setBounds(x, l.outputY, w, StripLayout::kOutput);
}

RectF Strip::deviceArea(DeviceId device) const {
    const RectF r = slots_.isVisible() ? slots_.rowArea(device) : RectF{};
    return r.empty() ? r : r.moved(static_cast<float>(slots_.getX()), static_cast<float>(slots_.getY()));
}

// ------------------------------------------------------------------------------------------ drops
bool Strip::canDrop(const DragItem& item, float x, float y) {
    host_.draggedOver(*this, gfx::Point{x, y});
    const bool can = canDropOnTrack(ui, item, id_);
    if (can != dropping_) requestFrame();
    dropping_ = can;
    slots_.showGap(can && slots_.isVisible() ? slots_.gapFor(item, y - static_cast<float>(slots_.getY())) : std::nullopt);
    return can;
}

void Strip::dragLeft() {
    host_.draggedOver(*this, std::nullopt);
    dropping_ = false;
    slots_.showGap(std::nullopt);
    requestFrame();
}

void Strip::drop(const DragItem& item, float, float y) {
    const auto gap = slots_.isVisible() ? slots_.gapFor(item, y - static_cast<float>(slots_.getY())) : std::nullopt;
    dragLeft();
    dropOnTrack(ui, item, id_, gap ? gap->before : DeviceId());
}

// ------------------------------------------------------------------------------------------ frame
void Strip::tick(double dt) {
    // Values follow automation and MIDI controllers; without any there is nothing to ask for. Once more when that ends.
    const bool live = !track_->automation.empty() || !ui.project().midiMap.empty() || ui.session.midiMapper().learning();
    if (std::exchange(live_, live) || live) {
        panParam_.update();
        faderParam_.update();
        levelParam_.update();
        sends_.update();
    }
    arm_.setBlinking(track_->armed && ui.engine().transport().recording);

    dim_.set(audible_ ? 0.0f : 1.0f);
    selected_.set(isSelected() ? 1.0f : 0.0f);
    hover_.set(isHoveredWithin() ? 1.0f : 0.0f);
    drop_.set(dropping_ ? 1.0f : 0.0f);
    lift_.set(lifted_ ? 1.0f : 0.0f);
    for (Spring* s : {&dim_, &selected_, &hover_, &drop_, &lift_}) {
        if (ui.reducedMotion) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
    if (changed_.step(dt)) requestFrame();
    if (ui.reducedMotion) appear_.finish();
    else if (appear_.step(dt)) requestFrame();
    // What cannot be heard steps back. The buttons that change it stay bright.
    const float there = 1.0f - 0.55f * clamp01(dim_);
    for (View* v : std::initializer_list<View*>{&slots_, &sends_, &pan_, &fader_, &meter_, &level_}) v->opacity = there;
}

void Strip::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    if (e.mods.isPopupMenu()) {
        host_.showMenu(id_, *this, mouseX(e), mouseY(e));
        return;
    }
    host_.clicked(id_, e.mods);
    if (e.getNumberOfClicks() == 2) host_.openDevice(id_, {});
}

std::string Strip::hintText() {
    return name() + "  " + trackKind(ui, *track_) + ui.tr(" · Click selects, Shift and ", " · 点击选中，Shift 和 ") + shortcutText("ctrl") + ui.tr(" select more · Double-click opens the devices", " 多选 · 双击打开设备链");
}

void Strip::drawMarks(Canvas& c) const {
    const Theme& t = theme();
    const float x = static_cast<float>(layout_.marksX), alpha = 1.0f - 0.55f * clamp01(dim_), thin = c.hairline();
    for (const int db : kMarks) {
        if (db == 12) continue;                  // the highest peak is written beside it, and a dash in front would look like a minus
        const float y = yOfLevel(layout_, db);
        c.rect({x - (db == 0 ? 1.0f : 0.0f), y - thin / 2.0f, db == 0 ? 5.0f : 3.0f, thin}, (db == 0 ? t.textDim : t.textFaint.fade(0.6f)).fade(alpha));
    }
    if (layout_.numbersX >= 0) {
        const gfx::ScopedAlpha dim(c, alpha);
        drawScaleNumbers(c, t, layout_, static_cast<float>(layout_.numbersX));
    }
}

void Strip::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r{0.0f, 0.0f, static_cast<float>(layout_.width), static_cast<float>(layout_.height)};
    if (lift_ > 0.01f) {
        const Overdraw room(c, area());
        c.shadow(r.moved(0.0f, 4.0f), t.panelRadius, 14.0f, t.shadow.fade(clamp01(lift_)));
    }
    if (const float ai = ui.watch != nullptr ? ui.watch->aiGlow(id_) : 0.0f; ai > 0.0f) {
        // An AI has changed it. The light is behind the strip, so that everything on it keeps its colour.
        const Overdraw room(c, area());
        c.glow({0.0f, 0.0f, std::min(r.w, area().w), r.h}, t.panelRadius, 8.0f, t.ai.withAlpha(0.7f * ai * t.glow));       // a new strip is still growing
    }
    // For everything in the strip, also its children; drawOver() ends it.
    c.setDissolve(std::max(dissolve_, 1.0f - appear_.easeOut()));
    const float on = clamp01(selected_);
    gfx::BoxStyle s;
    s.fill = t.panelHeader.mix(t.raised, std::max(0.6f * on, 0.2f * clamp01(hover_)));     // rows and knobs have to stand out on it
    s.radius = t.panelRadius;
    s.highlight = t.highlight;
    c.box(r, s);
    if (drop_ > 0.01f) c.box(r, t.accent.withAlpha(0.10f * clamp01(drop_)), t.panelRadius);
    drawMarks(c);
}

void Strip::drawProposal(Canvas& c) const {
    const Theme& t = theme();
    if (proposed_.volume) {
        // A second handle where the AI wants it, and the way to it.
        const float x = static_cast<float>(layout_.faderX) + static_cast<float>(layout_.faderWidth) / 2.0f, from = yOfLevel(layout_, track_->volumeDb), to = yOfLevel(layout_, *proposed_.volume);
        c.setSnap(false);
        c.box({x - 1.0f, std::min(from, to), 2.0f, std::abs(to - from)}, t.ai.withAlpha(0.8f), 1.0f);
        c.setSnap(true);
        const RectF handle{x - Fader::kHandleWidth / 2.0f, to - Fader::kHandleHeight / 2.0f, Fader::kHandleWidth, Fader::kHandleHeight};
        c.box(handle, t.ai.withAlpha(0.22f), t.controlRadius);
        c.outline(handle, t.ai, t.controlRadius, 1.2f);
        c.box({handle.x + 4.0f, handle.cy() - 0.75f, handle.w - 8.0f, 1.5f}, t.ai, 0.75f);
    }
    if (proposed_.pan && pan_.isVisible()) {
        const float x = static_cast<float>(pan_.getX()) + pan_.xOf(*proposed_.pan), y = static_cast<float>(pan_.getY()) + static_cast<float>(pan_.getHeight()) / 2.0f;
        c.circle(x, y, 5.0f, t.ai.withAlpha(0.25f), t.ai, 1.4f);
    }
    const auto ring = [&](const TogglePill& pill) { c.outline({static_cast<float>(pill.getX()) - 1.0f, static_cast<float>(pill.getY()) + 0.5f, static_cast<float>(pill.getWidth()) + 2.0f, static_cast<float>(pill.getHeight()) - 1.0f}, t.ai, 5.0f, 1.4f); };
    if (proposed_.mute) ring(mute_);
    if (proposed_.solo) ring(solo_);
}

void Strip::drawOver(Canvas& c) {
    const Theme& t = theme();
    const RectF r{0.0f, 0.0f, static_cast<float>(layout_.width), static_cast<float>(layout_.height)};
    if (proposed_.any) drawProposal(c);
    if (proposed_.removed) {
        // An AI wants to delete it.
        c.stripes(r, t.ai.withAlpha(0.20f), t.ai.withAlpha(0.06f), 9.0f, 0.0f, t.panelRadius);
        c.outline(r, t.ai, t.panelRadius, 1.4f);
    }
    if (const float lit = std::max(clamp01(selected_) * (ui.editor().track == id_ ? 0.9f : 0.55f), clamp01(drop_)); lit > 0.01f) c.outline(r, t.accent.withAlpha(lit), t.panelRadius, 1.0f + 0.5f * clamp01(drop_));
    if (const float lit = changed_.value(); lit > 0.01f) c.outline(r, t.accent.withAlpha(lit), t.panelRadius, 2.0f);
    c.setDissolve(0.0f);
    const float ai = ui.watch != nullptr ? ui.watch->aiGlow(id_) : 0.0f;
    if (ai <= 0.0f) return;
    c.outline(r, t.ai.withAlpha(ai), t.panelRadius, 1.6f);
}

}  // namespace bitlody::ui::mixer
