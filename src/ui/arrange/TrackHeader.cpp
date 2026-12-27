#include "ui/arrange/TrackHeader.h"

#include "engine/Engine.h"
#include "ui/SongWatch.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace bitlody::ui::arrange {

using Cursor = juce::MouseCursor;

namespace {

ParamRef stripParam(const char* name) { return ParamRef{{}, name}; }

// Filled icons are easier to recognise when they are small. Pictures of waves are lines, and would be a box when filled.
std::string filled(const std::string& icon) { return icon.rfind("wave", 0) == 0 || icon.find('.') != std::string::npos ? icon : icon + ".fill"; }

}  // namespace

TrackHeader::TrackHeader(UiContext& context, HeaderList& list, Stage& stage, const Row& row)
    : RowHeader(context, list, stage, row),
      led_(context, &Theme::good, Caption("On · click to mute", "发声中 · 点击静音")),
      solo_(context, "S", &Theme::solo, Caption("Solo", "独奏")),
      arm_(context, "R", &Theme::record, Caption("Arm for recording", "待录")),
      volume_(context, *mixerParam("volume")),
      pan_(context, *mixerParam("pan")),
      volumeParam_(volume_, row.track, stripParam("volume")),
      panParam_(pan_, row.track, stripParam("pan")),
      meter_(context, 1, true),
      lock_(context, "lock-simple-open", Caption("Lock for AI", "锁定（AI 不能改）"), Button::Look::flat),
      lanes_(context, "bezier-curve", Caption("Show automation", "显示自动化"), Button::Look::flat) {
    const std::string prefix = "arrange." + row.track.str();
    id = prefix;
    led_.id = prefix + ".on";
    solo_.id = prefix + ".solo";
    arm_.id = prefix + ".arm";
    volume_.id = prefix + ".volume";
    pan_.id = prefix + ".pan";
    lock_.id = prefix + ".lock";
    lanes_.id = prefix + ".automation";
    meter_.id = prefix + ".meter";

    using Flag = HeaderList::Flag;
    const auto wire = [this](auto& control, Flag flag) {
        control.onToggle = [this, &control, flag](bool on) { list_.setFlag(trackId(), flag, on, control.mods); };
        control.onSweep = [this, flag](const juce::MouseEvent& e) { list_.sweepFlag(trackId(), flag, mouseY(e.getEventRelativeTo(&list_))); };
        control.onRelease = [this] {
            list_.endSweep();
            ui.doc().endGesture();
        };
    };
    wire(led_, Flag::heard);
    wire(solo_, Flag::solo);
    wire(arm_, Flag::armed);

    const auto partners = [this] { return list_.meant(trackId()); };
    volumeParam_.partners = partners;
    panParam_.partners = partners;
    led_.radius = 4.0f;
    pan_.showsLabel = false;
    pan_.radius = 10.5f;
    meter_.setInterceptsMouseClicks(false, false);
    meter_.source = [this] {
        const auto m = ui.engine().meter(trackId());
        const float peak = std::max(m.peakL, m.peakR);
        return LedMeter::Levels{peak, peak};
    };
    lock_.iconSize = 12.0f;
    lock_.onClick = [this] {
        const Track* t = track();
        if (t == nullptr) return;
        Json ids = Json::array();
        for (const TrackId k : list_.meant(t->id)) ids.push_back(k.str());
        ui.run("track_lock", {{"track", ids}, {"on", !t->locked}});
    };
    lanes_.iconSize = 13.0f;
    lanes_.toggles = true;
    lanes_.onToggle = [this](bool on) { list_.showLanes(trackId(), on); };
    for (View* v : std::initializer_list<View*>{&led_, &solo_, &arm_, &volume_, &pan_, &meter_, &lock_, &lanes_}) addAndMakeVisible(*v);
    if (const Track* t = track()) {
        type_ = t->type;
        open_.snap(t->folded ? 0.0f : 1.0f);
    }
    layOut();
}

void TrackHeader::follow(const Row& row) {
    const bool moved = row.depth != row_.depth;
    RowHeader::follow(row);
    const Track* t = track();
    if (moved || (t != nullptr && t->type != type_)) {
        if (t != nullptr) type_ = t->type;
        layOut();
    }
}

void TrackHeader::layOut() {
    const float h = std::max(1.0f, row_.full > 0.0f ? row_.full : row_.height), x = left(), right = size::headers - 6.0f;
    const bool isGroup = type_ == TrackType::group, isMaster = type_ == TrackType::master, two = h >= 40.0f, records = type_ == TrackType::instrument || type_ == TrackType::audio;
    const float line = two ? 14.5f : h / 2.0f;                  // middle of the first line
    at_ = {};
    at_.volume = two;
    at_.pan = two;
    at_.more = h >= 66.0f;
    at_.stripe = {x, 1.0f, 7.0f, h - 2.0f};
    at_.caret = isGroup ? RectF{x + 5.0f, line - 9.0f, 16.0f, 18.0f} : RectF{};
    at_.icon = {x + (isGroup ? 20.0f : 12.0f), line - 8.0f, 16.0f, 16.0f};
    const float nameX = x + (isGroup ? 40.0f : 34.0f);
    // From the right: meter, pan, the two letters and the light. In small headers the letters take the place of pan.
    const float shift = two ? 0.0f : 27.0f;
    const float ledX = right - 80.0f + shift, nameRight = isMaster ? right - 38.0f + (two ? 0.0f : 24.0f) : ledX - 8.0f;
    at_.name = {nameX, line - 9.0f, std::max(10.0f, nameRight - nameX), 18.0f};

    const auto put = [](juce::Component& c, float px, float py, float w, float height) { c.setBounds(juce::roundToInt(px), juce::roundToInt(py), juce::roundToInt(w), juce::roundToInt(height)); };
    led_.setVisible(!isMaster);
    solo_.setVisible(!isMaster);
    arm_.setVisible(records);
    put(led_, ledX - 9.0f, line - 10.0f, 18.0f, 20.0f);
    put(solo_, right - 71.0f + shift, line - 10.0f, 17.0f, 20.0f);
    put(arm_, right - 51.0f + shift, line - 10.0f, 17.0f, 20.0f);
    volume_.setVisible(at_.volume);
    const float volumeX = x + 28.0f;
    put(volume_, volumeX, 22.0f, right - 40.0f - volumeX + 6.0f, 20.0f);
    pan_.setVisible(at_.pan);
    put(pan_, right - 34.0f, 11.0f, 26.0f, 26.0f);
    put(meter_, right - 7.0f, 5.0f, 5.0f, h - 10.0f);
    // Where there is a third line it holds more; else the lock sits below the icon.
    const bool canLock = !isMaster && two;
    if (at_.more) put(lock_, right - 34.0f, 44.0f, 22.0f, 20.0f);
    else put(lock_, x + 9.0f, 23.0f, 22.0f, 19.0f);
    lock_.setVisible(canLock);
    put(lanes_, right - 58.0f, 44.0f, 22.0f, 20.0f);
    lanes_.setVisible(at_.more);
    if (name_ != nullptr && name_->isVisible()) put(*name_, at_.name.x - 5.0f, at_.name.y - 2.0f, at_.name.w + 10.0f, 22.0f);
}

// ------------------------------------------------------------------------------------------- mouse
void TrackHeader::mouseMove(const juce::MouseEvent& e) {
    RowHeader::mouseMove(e);
    const float x = mouseX(e), y = mouseY(e);
    if ((at_.stripe.contains(x, y) || at_.caret.contains(x, y)) && !list_.isEdge(y + static_cast<float>(getY()))) setMouseCursor(Cursor(Cursor::PointingHandCursor));
}

bool TrackHeader::pressedAt(float x, float y, const juce::MouseEvent& e) {
    if (at_.caret.contains(x, y)) {
        fold(e.mods.isAltDown());
        return true;
    }
    if (at_.stripe.contains(x, y) && !e.mods.isAnyModifierKeyDown() && type_ != TrackType::master) {
        if (!ui.editor().isSelected(trackId())) selectTrack(ui, trackId());
        chooseColor();
        return true;
    }
    return false;
}

void TrackHeader::doubleClickedAt(float x, float y) {
    if (at_.name.contains(x, y) && type_ != TrackType::master) {
        rename();
        return;
    }
    selectTrack(ui, trackId());
    ui.run("ui_show", {{"panel", "devices"}});
}

void TrackHeader::fold(bool all) {
    const Track* t = track();
    if (t == nullptr) return;
    const bool folded = !t->folded;
    Json ids = Json::array({t->id.str()});
    if (all)
        for (const auto& k : stage_.index.song().tracks)
            if (k->type == TrackType::group && k->parent == t->parent && k->id != t->id) ids.push_back(k->id.str());
    ui.run("track_view", {{"track", ids}, {"folded", folded}});
}

void TrackHeader::chooseColor() {
    const Track* t = track();
    if (t == nullptr || ui.overlay == nullptr) return;
    Json ids = Json::array();
    for (const TrackId k : list_.meant(t->id)) ids.push_back(k.str());
    UiContext* u = &ui;
    MenuItem colors = colorItem(ui, t->color, [u, ids](int color) { u->run("track_set", {{"track", ids}, {"color", color}}); });
    ui.overlay->showMenu(std::move(colors.submenu), *this, at_.stripe);
}

bool TrackHeader::rename() {
    const Track* t = track();
    if (t == nullptr || type_ == TrackType::master) return false;
    name_ = std::make_unique<TextField>(ui);
    name_->id = id + ".name";
    name_->font = gfx::fonts::strong;
    name_->setText(t->name);
    name_->onCommit = [this](const std::string& text) { finishNaming(text, 0); };
    name_->onCancel = [this] { finishNaming({}, 0); };
    name_->onKey = [this](const juce::KeyPress& key) {
        if (key.getKeyCode() != juce::KeyPress::tabKey) return false;
        finishNaming(name_->text(), key.getModifiers().isShiftDown() ? -1 : 1);
        return true;
    };
    addAndMakeVisible(*name_);
    layOut();
    name_->startTyping();
    return true;
}

void TrackHeader::finishNaming(const std::string& name, int step) {
    if (name_ == nullptr || !name_->isVisible()) return;
    name_->setVisible(false);                       // this runs inside a callback of the field, so it is deleted later
    const Track* t = track();
    if (t == nullptr) return;
    if (!name.empty() && name != t->name) ui.run("track_set", {{"track", t->id.str()}, {"name", name}});
    if (step == 0) return;
    const auto& rows = stage_.rows.all();
    const auto me = std::find_if(rows.begin(), rows.end(), [&](const Row& r) { return r.isTrack() && r.track == trackId(); });
    if (me == rows.end()) return;
    for (int i = static_cast<int>(me - rows.begin()) + step; i >= 0 && i < static_cast<int>(rows.size()); i += step)
        if (const Row& r = rows[static_cast<std::size_t>(i)]; r.isTrack() && r.index >= 0) {
            selectTrack(ui, r.track);
            list_.rename(r.track);
            return;
        }
}

// ------------------------------------------------------------------------------------------- picture
void TrackHeader::readTrack(const Track& t) {
    if (version_ == stage_.index.version() && chinese_ == ui.chinese) return;
    version_ = stage_.index.version();
    chinese_ = ui.chinese;
    icon_ = t.type == TrackType::group && !t.folded ? "folder-open.fill" : filled(trackIcon(t));
    kind_ = trackKind(ui, t);
    title_ = t.type == TrackType::master ? ui.tr("Master", "主输出") : t.name;
    if (t.frozenMedia) title_ = "[" + ui.label("track.frozen") + "] " + title_;
}

void TrackHeader::tick(double dt) {
    const Track* t = track();
    if (t == nullptr) return;
    readTrack(*t);
    const EditorState& e = ui.editor();
    const bool isHeard = stage_.index.isHeard(t->id), isDim = !isHeard;
    if (color_ != t->color || dim_ != isDim || !placed_) {
        color_ = t->color;
        dim_ = isDim;
        volume_.tint = isDim ? Tint(&Theme::textFaint) : Tint::track(t->color);
        pan_.tint = volume_.tint;
    }
    led_.setOn(!t->mute);
    solo_.setOn(t->solo);
    arm_.setOn(t->armed);
    arm_.setBlinking(ui.engine().transport().recording);
    (void) volumeParam_.update();
    (void) panParam_.update();
    lock_.setIcon(t->locked ? "lock-simple.fill" : "lock-simple-open");
    lock_.iconTint = t->locked ? Tint(&Theme::warn) : Tint(&Theme::textFaint);
    const bool isNear = isHoveredWithin();
    lock_.opacity = t->locked || at_.more ? 1.0f : isNear ? 1.0f : 0.0f;
    lanes_.setOn(std::any_of(t->automation.begin(), t->automation.end(), [](const auto& l) { return l->visible; }));
    if (name_ != nullptr && (!name_->isVisible() || !name_->hasFocus())) {
        finishNaming({}, 0);
        name_.reset();
    }

    hover_.set(isNear ? 1.0f : 0.0f);
    chosen_.set(e.isSelected(t->id) ? 1.0f : 0.0f);
    heard_.set(isHeard ? 1.0f : 0.0f);
    open_.set(t->folded ? 0.0f : 1.0f);
    for (Spring* s : {&hover_, &chosen_, &heard_, &open_}) {
        if (ui.reducedMotion || !placed_) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
    placed_ = true;
}

void TrackHeader::draw(Canvas& c) {
    const Track* t = track();
    if (t == nullptr) return;
    const Theme& th = theme();
    const TrackColors& colors = th.track(t->color);
    drawRails(c);
    RectF b = box();
    b.h = std::max(4.0f, row_.height - 2.0f);
    const float chosen = std::clamp(chosen_.value(), 0.0f, 1.0f), over = std::clamp(hover_.value(), 0.0f, 1.0f), heard = std::clamp(heard_.value(), 0.0f, 1.0f);
    Color face = th.panelHeader.mix(th.raised, chosen);
    face = face.mix(th.raisedHover, over * (0.30f + 0.12f * chosen));
    if (row_.carried) face = th.raisedHover;
    c.box(b, face, 5.0f);
    const bool isCurrent = ui.editor().track == t->id;
    if (chosen > 0.01f) c.outline(b, (isCurrent ? th.accent : th.textFaint).withAlpha((isCurrent ? 0.55f : 0.35f) * chosen), 5.0f, 1.0f);
    if (row_.carried) c.outline(b, th.accent, 5.0f, 1.25f);
    gfx::BoxStyle stripe;
    stripe.fill = colors.base.withAlpha(0.45f + 0.55f * heard);
    stripe.radius = 5.0f;
    stripe.corners = gfx::topLeft | gfx::bottomLeft;
    c.box({b.x, b.y, 5.0f, b.h}, stripe);
    if (const float glow = ui.watch->aiGlow(t->id); glow > 0.0f) {
        c.box(b, th.ai.withAlpha(0.14f * glow), 5.0f);
        c.outline(b, th.ai.withAlpha(0.9f * glow), 5.0f, 1.5f);
    }

    const Color ink = th.text.mix(th.textFaint, 1.0f - heard);
    if (type_ == TrackType::group) c.iconIn(open_.value() > 0.5f ? "caret-down.fill" : "caret-right.fill", at_.caret, 9.0f, th.textDim.mix(th.text, over));
    c.iconIn(icon_, at_.icon, 16.0f, colors.base.mix(th.textFaint, 0.7f * (1.0f - heard)));
    if (!isTyping()) {
        const gfx::ScopedVerbatim literal(c, t->type != TrackType::master);
        c.textIn(gfx::fonts::strong, at_.name, title_, ink);
    }
    if (at_.more) c.textIn(gfx::fonts::small, {at_.name.x, 45.0f, size::headers - 6.0f - 62.0f - at_.name.x, 18.0f}, kind_, th.textDim);
}

std::string TrackHeader::hintText() {
    const Track* t = track();
    if (t == nullptr) return {};
    if (t->type == TrackType::master) return ui.tr("Master · Double-click opens its devices", "主输出 · 双击打开设备链");
    const std::string name = "“" + t->name + "”";
    return ui.tr("Track " + name + " · Drag to reorder · Double-click name to rename · Double-click to open devices", "轨道" + name + " · 拖动换位 · 双击名字改名 · 双击空白开设备链");
}

// ------------------------------------------------------------------------------------ of a proposal
void ProposedHeader::draw(Canvas& c) {
    const Project* song = ui.watch->proposed();
    const Track* t = song != nullptr ? song->findTrack(trackId()) : nullptr;
    if (t == nullptr) return;
    const Theme& th = theme();
    const RectF b = box();
    c.box(b, th.aiSoft, 5.0f);
    c.outline(b, th.ai.withAlpha(0.75f), 5.0f, 1.0f);
    const float line = b.cy();
    c.iconIn(filled(trackIcon(*t)), {b.x + 12.0f, line - 8.0f, 16.0f, 16.0f}, 16.0f, th.ai);
    const gfx::ScopedVerbatim literal(c);
    c.textIn(gfx::fonts::strong, {b.x + 34.0f, line - 9.0f, b.w - 64.0f, 18.0f}, t->name, th.text);
    c.iconIn("sparkle.fill", {b.right() - 26.0f, line - 8.0f, 16.0f, 16.0f}, 12.0f, th.ai);
}

std::string ProposedHeader::hintText() { return ui.tr("The AI suggests this track · Accept or reject the proposal to decide", "AI 建议添加这条轨道 · 接受或放弃建议来决定"); }

}  // namespace bitlody::ui::arrange
