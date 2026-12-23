#include "ui/stepgrid/StepHeads.h"

#include "devices/chip/ChipInstruments.h"
#include "ui/SongWatch.h"
#include "ui/controls/Button.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Value.h"
#include "ui/stepgrid/StepRows.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace bitlody::ui::stepgrid {

namespace {

constexpr int kLightX = 6, kLight = 24, kKnob = 26, kPanX = 27, kLevelX = 55, kNameX = 88, kSlimNameX = 32, kEnd = 6;

const ParamSpec& padSpec(const char* id) {
    const auto& all = drumPadParams();
    const auto it = std::find_if(all.begin(), all.end(), [&](const ParamSpec& p) { return p.id == id; });
    return it != all.end() ? *it : all.front();
}

// The light of a row knows which keys were held when it was clicked.
class RowLight final : public LedDot {
public:
    using LedDot::LedDot;
    std::function<void()> onSolo;
    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isCommandDown() && !e.mods.isPopupMenu()) {
            if (acceptPress(e) && onSolo) onSolo();
            return;
        }
        LedDot::mouseDown(e);
    }
};

// Rows scroll under the pointer, so the plain wheel belongs to them; with Alt it turns the knob.
class PadKnob final : public Knob {
public:
    using Knob::Knob;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (e.mods.isAltDown()) Knob::mouseWheelMove(e, wheel);
        else juce::Component::mouseWheelMove(e, wheel);
    }
};

// The name of a row on a raised face with its colour at the left edge.
class RowName final : public Control {
public:
    RowName(UiContext& context, StepModel& model, int row) : Control(context), model_(model), row_(row) { focusable = false; }
    std::function<void()> onRename;
    std::function<void(float x, float y)> onRowMenu;
    Spring drop{0.0f, 0.1f};

    void draw(Canvas& c) override {
        if (row_ >= model_.rows().count()) return;
        const Theme& t = theme();
        const StepRow& row = model_.rows()[row_];
        const bool melodic = model_.rows().kind == StepRows::Kind::melodic;
        const Overdraw room(c, area());
        const float on = chosen_, rad = paint::radius(t, area().h);
        Color base = t.raised.mix(t.raisedHover, 0.85f * std::max(hover(), 0.75f * on));
        if (melodic && row.black) base = base.mix(t.dark ? t.panel : t.line, 0.45f);
        const RectF face = paint::raised(c, t, area(), base, rad, hover(), press());
        drawRipple(c, face, rad, t.text.fade(0.5f));
        if (on > 0.02f) c.outline(face, t.accent.fade(0.75f * on), rad, 1.0f);
        if (drop > 0.02f) c.outline(face.inset(-1.0f), t.accent.fade(drop), rad + 1.0f, 2.0f);

        const bool muted = model_.isRowMuted(row_);
        const Color own = t.track(row.color).base;
        const RectF stripe{face.x, face.y + 4.0f, 3.0f + 1.0f * on, face.h - 8.0f};
        if (level_ > 0.02f) c.glow(stripe, 1.5f, 5.0f + 5.0f * level_, own.withAlpha(std::min(1.0f, 1.2f * level_) * std::max(0.35f, t.glow)));
        c.box(stripe, own.lighter(t.dark ? 0.45f * level_ : 0.0f).fade(muted ? 0.35f : 1.0f), 1.5f);
        const Color ink = muted ? t.textFaint : t.textDim.mix(t.text, std::max({hover(), on, 0.55f}));
        c.textIn(melodic ? gfx::fonts::small : gfx::fonts::body, {face.x + 12.0f, face.y, face.w - 16.0f - (row.root ? 10.0f : 0.0f), face.h}, row.name, ink);
        if (row.root) c.circle(face.right() - 9.0f, face.cy(), 2.2f, t.accent.fade(muted ? 0.4f : 0.9f));
        if (const float glow = ui.watch->aiGlow(model_.rows().device); glow > 0.0f) c.outline(face, t.ai.withAlpha(glow), rad, 1.5f);
    }

    void tick(double dt) override {
        Control::tick(dt);
        chosen_.set(model_.row == row_ ? 1.0f : 0.0f);
        animate(chosen_, dt);
        animate(drop, dt);
        // Rises at once and falls slowly, like the meters.
        const float now = model_.levelOf(row_);
        const float next = now > level_ ? now : std::max(now, level_ - static_cast<float>(dt) * 3.5f);
        if (next != level_) requestFrame();
        level_ = next < 0.004f ? 0.0f : next;
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu()) model_.row = row_;
        if (!acceptPress(e)) return;
        model_.row = row_;
        sink(mouseX(e), mouseY(e));
        if (e.getNumberOfClicks() == 2 && onRename) {
            rise();
            onRename();
            return;
        }
        // Louder towards the right end, as on the keys of the piano roll.
        model_.hold(row_, 50 + static_cast<int>(std::lround(70.0f * std::clamp(mouseX(e) / std::max(1.0f, area().w), 0.0f, 1.0f))));
    }
    void mouseUp(const juce::MouseEvent& e) override {
        View::mouseUp(e);
        model_.release();
        rise();
    }

protected:
    void contextMenu(float x, float y) override {
        if (const auto open = onRowMenu) open(x, y);
    }
    std::string describe() const override {
        if (row_ >= model_.rows().count()) return {};
        std::string text = model_.rows()[row_].name;
        if (model_.rows().kind != StepRows::Kind::melodic) text += " (" + std::to_string(model_.rows()[row_].pitch) + ")";
        text += ui.tr(" · Press to hear and select", " · 按住试听并选中");
        if (onRename) text += ui.tr(" · Double-click to rename", " · 双击改名");
        return text + ui.tr(" · Right-click for fills, Euclid and more", " · 右键填充、欧几里得等");
    }

private:
    StepModel& model_;
    const int row_;
    Spring chosen_{0.0f, 0.1f};
    float level_ = 0.0f;
};

}  // namespace

// ----------------------------------------------------------------------------------------------- one row
class StepHeads::Head final : public View {
public:
    Head(StepHeads& owner, int row) : View(owner.ui), owner_(owner), model_(owner.model_), row_(row), light_(owner.ui, &Theme::good), name_(owner.ui, owner.model_, row) {
        const StepRow& r = model_.rows()[row];
        id = "steps.row" + std::to_string(r.pitch);
        light_.id = id + ".on";
        name_.id = id + ".name";
        light_.focusable = false;
        light_.onToggle = [this](bool on) { model_.setRowMuted(row_, !on); };
        light_.onSolo = [this] { model_.toggleSolo(row_); };
        light_.onMenu = [this](float x, float y) { owner_.onMenu(row_, light_, x, y); };
        name_.onRowMenu = [this](float x, float y) { owner_.onMenu(row_, name_, x, y); };
        if (r.pad >= 0) name_.onRename = [this] { owner_.onRename(row_); };
        addAndMakeVisible(light_);
        addAndMakeVisible(name_);
        if (r.pad >= 0) {
            pan_ = makeKnob(r, "pan");
            level_ = makeKnob(r, "level");
        }
    }

    void place(bool knobs) {
        const int y = (getHeight() - kLight) / 2;
        light_.setBounds(kLightX, y, kLight, kLight);
        for (Knob* k : {pan_.get(), level_.get()})
            if (k != nullptr) k->setVisible(knobs);
        if (pan_) pan_->setBounds(kPanX, (getHeight() - kKnob) / 2, kKnob, kKnob);
        if (level_) level_->setBounds(kLevelX, (getHeight() - kKnob) / 2, kKnob, kKnob);
        const int x = knobs ? kNameX : kSlimNameX, margin = std::min(5, getHeight() / 8);
        name_.setBounds(x, margin, std::max(20, getWidth() - x - kEnd), getHeight() - 2 * margin);
    }

    void showPad(const DrumPadSettings& pad) {
        if (pan_) pan_->setValue(pad.pan);
        if (level_) level_->setValue(pad.level);
    }
    void showDrop(bool here) { name_.drop.set(here ? 1.0f : 0.0f); }

    void tick(double) override {
        const bool muted = model_.isRowMuted(row_), solo = model_.isSolo(row_);
        light_.setOn(!muted);
        if (solo != solo_) light_.setTint((solo_ = solo) ? &Theme::solo : &Theme::good);
        if (ui.hovered == &light_)
            light_.hint = std::string(muted ? ui.tr("Muted · Click to hear it again", "已静音 · 点击恢复") : ui.tr("On · Click mutes the row", "开 · 点击静音这一行")) + " · " + shortcutText("ctrl")
                          + (solo ? ui.tr("-click ends solo", " 点击取消独奏") : ui.tr("-click plays it alone", " 点击独奏"));
    }

private:
    std::unique_ptr<Knob> makeKnob(const StepRow& row, const char* param) {
        ParamSpec spec = padSpec(param);
        if (spec.id == "pan") spec.def = drumPads()[static_cast<std::size_t>(row.pad)].pan;
        auto knob = std::make_unique<PadKnob>(ui, spec);
        knob->id = id + "." + param;
        knob->showsLabel = false;
        knob->focusable = false;
        const DeviceId drums = model_.rows().device;
        const int pad = row.pad;
        const std::string label = row.name + " " + ui.tr(spec.name, spec.nameZh), key = "pad:" + drums.str() + "." + std::to_string(pad) + "." + param;
        UiContext* u = &ui;
        knob->onChange = [u, drums, pad, param, label, key](double value) { u->edit(label, key, [&](Project& p) { setPad(p, drums, pad, param, value); }); };
        knob->onEnd = [u] { u->doc().endGesture(); };
        addAndMakeVisible(*knob);
        return knob;
    }

    StepHeads& owner_;
    StepModel& model_;
    const int row_;
    RowLight light_;
    RowName name_;
    std::unique_ptr<Knob> pan_, level_;
    bool solo_ = false;
};

// ------------------------------------------------------------------------------------------------- all
StepHeads::StepHeads(UiContext& context, StepModel& model, Scroller& scroll) : View(context), model_(model), scroll_(scroll) {
    id = "steps.heads";
    addAndMakeVisible(strip_);
}

StepHeads::~StepHeads() = default;

int StepHeads::widthFor(const StepRows& rows, int available) {
    const bool knobs = rows.kind == StepRows::Kind::drumMachine && available >= 440;
    return knobs ? 206 : rows.kind == StepRows::Kind::melodic ? 104 : std::clamp(available / 4, 104, 150);
}

void StepHeads::rebuild() {
    const auto& rows = model_.rows();
    heads_.clear();
    for (int i = 0; i < rows.count(); ++i) {
        auto head = std::make_unique<Head>(*this, i);
        head->setBounds(0, i * rowHeight, getWidth(), rowHeight);
        head->place(rows[i].pad >= 0 && getWidth() > kNameX + 60);
        strip_.addAndMakeVisible(*head);
        heads_.push_back(std::move(head));
    }
    strip_.setBounds(0, -static_cast<int>(std::lround(scroll_.position())), getWidth(), std::max(1, rows.count() * rowHeight));
    padState_ = nullptr;
    readPads();
    requestFrame();
}

// The knobs follow the state of the drum machine; parsing it is only worth it after a change.
void StepHeads::readPads() {
    if (model_.rows().kind != StepRows::Kind::drumMachine || !model_.track()) return;
    for (const auto& d : model_.track()->devices) {
        if (d->id != model_.rows().device || d->state.id() == padState_) continue;
        padState_ = d->state.id();
        const auto pads = drumPadSettings(*d->state);
        for (std::size_t i = 0; i < heads_.size() && static_cast<int>(i) < model_.rows().count(); ++i)
            if (const int pad = model_.rows()[static_cast<int>(i)].pad; pad >= 0) heads_[i]->showPad(pads[static_cast<std::size_t>(pad)]);
    }
}

void StepHeads::showDrop(int row) {
    if (row == drop_) return;
    drop_ = row;
    for (std::size_t i = 0; i < heads_.size(); ++i) heads_[i]->showDrop(static_cast<int>(i) == row);
    requestFrame();
}

void StepHeads::tick(double) {
    readPads();
    if (const int y = -static_cast<int>(std::lround(scroll_.position())); y != strip_.getY()) strip_.setTopLeftPosition(0, y);
}

void StepHeads::draw(Canvas&) {}

void StepHeads::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isAltDown() || e.mods.isCommandDown()) return;
    scroll_.moveBy(-wheelDistance(wheel.deltaY, wheel), !wheel.isSmooth);
    requestFrame();
}

}  // namespace bitlody::ui::stepgrid
