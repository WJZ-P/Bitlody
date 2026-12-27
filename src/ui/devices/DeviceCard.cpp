#include "ui/devices/DeviceCard.h"

#include "ui/Overlay.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/controls/Meter.h"
#include "ui/controls/Paint.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {
constexpr float kTitleX = 45.0f, kLeastPreset = 92.0f, kCompare = 36.0f, kMenu = 22.0f, kWidestTitle = 312.0f;        // of the parts of the title
}  // namespace

// The light of the card. Alt also decides about all others, as with a solo button.
class DeviceCard::Power final : public LedDot {
public:
    Power(DeviceCard& card) : LedDot(card.ui, &Theme::good), card_(card) {
        id = "device." + card.device().str() + ".power";
        radius = 3.8f;
        setTip({"On or bypassed\nAlt: only this one", "启用或旁通\nAlt：只保留这一个"});
        onToggle = [this](bool on) {
            if (mods_.isAltDown()) {
                devices::toggleSolo(ui, card_.device());
                setOn(card_.model().enabled);
            } else {
                devices::setBypassed(ui, card_.owner_.actingOn(card_.device()), !on);
            }
        };
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        mods_ = e.mods;
        LedDot::mouseDown(e);
    }
    std::string hintText() override { return ui.tr("Click to bypass · ", "点击旁通 · ") + shortcutText("alt") + ui.tr("-click bypasses all others", " 点击旁通其他所有设备"); }

private:
    DeviceCard& card_;
    juce::ModifierKeys mods_;
};

// A and B: two versions of the same sound.
class DeviceCard::Compare final : public Control {
public:
    explicit Compare(DeviceCard& card) : Control(card.ui), card_(card) {
        id = "device." + card.device().str() + ".compare";
        setTip({"Compare A/B\nTwo versions of this sound; the first click keeps this one as A", "A/B 对比\n同一设备的两个版本，第一次点击会把现在的声音留作 A"});
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        sink(mouseX(e), mouseY(e));
        card_.owner_.comparisons().toggle(card_.device());
    }
    void mouseUp(const juce::MouseEvent& e) override {
        rise();
        Control::mouseUp(e);
    }
    void tick(double dt) override {
        Control::tick(dt);
        place_.set(card_.owner_.comparisons().isB(card_.device()) ? 1.0f : 0.0f);
        animate(place_, dt);
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const RectF r = area();
        const float radius = paint::radius(t, r.h), w = (r.w - 3.0f) / 2.0f;
        const bool used = card_.owner_.comparisons().isUsed(card_.device());
        paint::inset(c, t, r, radius, hover());
        c.setSnap(!place_.moving());
        c.box({1.5f + w * place_, 1.5f, w, r.h - 3.0f}, used ? t.accent.withAlpha(0.9f) : t.raised, radius - 1.0f);
        c.setSnap(true);
        const Color on = used ? paint::onFill(t, t.accent) : t.text;
        c.textIn(fonts::tiny, {1.5f, 0.0f, w, r.h}, "A", t.textDim.mix(on, 1.0f - place_), Align::center);
        c.textIn(fonts::tiny, {1.5f + w, 0.0f, w, r.h}, "B", t.textDim.mix(on, place_), Align::center);
        drawRipple(c, r, radius, t.text);
    }

protected:
    std::string describe() const override { return ui.tr("Compare two versions of this sound", "比较同一声音的两个版本"); }

private:
    DeviceCard& card_;
    Spring place_{0.0f, 0.16f, 0.85f};
};

// -------------------------------------------------------------------------------------------- card
DeviceCard::DeviceCard(UiContext& context, CardOwner& owner, TrackId track, Cow<Device> device, bool folded)
    : View(context), owner_(owner), link_(context, track, std::move(device)), preset_(link_), menu_(context, "dots-three-vertical", {"More", "更多"}, Button::Look::flat), folded_(folded), fold_(folded ? 0.0f : 1.0f, 0.16f, 0.9f) {
    id = "device." + link_.id.str();
    power_ = std::make_unique<Power>(*this);
    compare_ = std::make_unique<Compare>(*this);
    menu_.id = id + ".menu";
    menu_.fireOnPress = true;
    menu_.onClick = [this] {
        // As with a right click: the device is the one that the keys and their menu items mean.
        owner_.press(*this, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
        if (ui.overlay != nullptr) ui.overlay->showMenu(owner_.menuFor(this->device()), menu_, menu_.area());
    };
    for (View* v : {static_cast<View*>(power_.get()), static_cast<View*>(&preset_), static_cast<View*>(compare_.get()), static_cast<View*>(&menu_)}) addAndMakeVisible(v);
    power_->setOn(model().enabled);
    on_.snap(model().enabled ? 1.0f : 0.0f);
    status_ = ui.engine().deviceStatus(this->device());
    chinese_ = ui.chinese;
    readTitle();
    if (!folded_) makeBody();
    setMouseCursor(juce::MouseCursor::NormalCursor);
}

DeviceCard::~DeviceCard() = default;

void DeviceCard::makeBody() {
    body_ = createDeviceBody(link_);
    body_->id = id + ".panel";
    addAndMakeVisible(*body_, 0);                           // below the title
    bodyHeight_ = -1.0f;
}

void DeviceCard::readTitle() {
    const Device& d = model();
    // A name that the user has given comes first; presets have a place of their own.
    const auto* spec = link_.spec;
    if (spec != nullptr && (d.name == spec->name || devices::factoryPresetOf(d) != nullptr)) title_ = ui.tr(spec->name, spec->nameZh);
    else title_ = d.isPlugin() && !d.plugin.name.empty() ? d.plugin.name : d.name;
}

// Words of another length: the panel is laid out again.
void DeviceCard::languageChanged() {
    chinese_ = ui.chinese;
    readTitle();
    bodyHeight_ = -1.0f;
    layOutTitle();
    if (body_ != nullptr) body_->relayout();
    requestFrame();
}

void DeviceCard::follow(const Cow<Device>& device) {
    if (!link_.follow(device)) return;
    power_->setOn(model().enabled);
    preset_.deviceChanged();
    if (body_ != nullptr) body_->deviceChanged();
    readTitle();
    layOutTitle();
    requestFrame();
}

void DeviceCard::setTint(Tint tint) {
    if (link_.tint.in(theme()) == tint.in(theme())) return;
    link_.tint = tint;
    link_.touch();
    requestFrame();
}

void DeviceCard::statusChanged() {
    status_ = ui.engine().deviceStatus(device());
    link_.touch();
    if (body_ != nullptr) body_->deviceChanged();
    requestFrame();
}

// ------------------------------------------------------------------------------------------- width
void DeviceCard::setFolded(bool folded, bool animated) {
    if (folded_ == folded) return;
    folded_ = folded;
    if (!folded && body_ == nullptr) makeBody();
    fold_.set(folded ? 0.0f : 1.0f);
    if (!animated || ui.reducedMotion) fold_.snap(fold_.target());
    layOutTitle();
    requestFrame();
}

float DeviceCard::finalWidth(float height) {
    if (leaving_) return 0.0f;
    if (folded_) return static_cast<float>(kFoldedWidth);
    const float inside = std::max(20.0f, height - static_cast<float>(kHeader + kPad));
    if (bodyHeight_ != inside && body_ != nullptr) {
        bodyHeight_ = inside;
        bodyWidth_ = body_->widthFor(inside);
    }
    return std::max(std::ceil(std::min(titleNeeds(), kWidestTitle)), std::ceil(bodyWidth_) + 2.0f * static_cast<float>(kPad));
}

float DeviceCard::titleNeeds() const { return kTitleX + ui.gfx.text.measure(fonts::strong, title_) + 14.0f + kLeastPreset + kCompare + 5.0f + kMenu + 6.0f; }

float DeviceCard::widthFor(float height) {
    if (leaving_) return leavingFrom_ * (1.0f - there_.easeInOut());
    if (!fold_.moving()) return finalWidth(height);
    const bool was = std::exchange(folded_, false);
    const float open = body_ != nullptr ? finalWidth(height) : static_cast<float>(kFoldedWidth);
    folded_ = was;
    return static_cast<float>(kFoldedWidth) + (open - static_cast<float>(kFoldedWidth)) * std::max(0.0f, fold_.value());
}

// -------------------------------------------------------------------------------------- animations
void DeviceCard::assemble() {
    if (ui.reducedMotion) return;
    there_.restart();
    requestFrame();
}

void DeviceCard::vanish(float height) {
    leavingFrom_ = widthFor(height);
    leaving_ = true;
    there_ = Progress(0.18f, false);
    if (ui.reducedMotion) there_.finish();
    setInterceptsMouseClicks(false, false);
    if (ui.particles != nullptr && !ui.reducedMotion)
        if (const auto* root = getTopLevelComponent()) ui.particles->crumble(areaIn(*root), link_.tint.in(theme()));
    requestFrame();
}

void DeviceCard::setLifted(bool lifted) {
    lift_.set(lifted ? 1.0f : 0.0f);
    requestFrame();
}

void DeviceCard::setMark(Mark mark) {
    if (mark_ == mark) return;
    if (mark != Mark::none) mark_ = mark;                   // fades out in its old meaning
    marked_.set(mark != Mark::none ? 1.0f : 0.0f);
    requestFrame();
}

void DeviceCard::tick(double dt) {
    link_.tick(dt);
    if (chinese_ != ui.chinese) languageChanged();
    const auto move = [&](Spring& s, float target) {
        s.set(target);
        if (ui.reducedMotion) s.snap(target);
        else if (s.step(dt)) requestFrame();
    };
    move(on_, model().enabled ? 1.0f : 0.0f);
    move(selected_, owner_.isSelected(device()) ? 1.0f : 0.0f);
    move(hover_, isHovered() ? 1.0f : 0.0f);
    move(marked_, marked_.target());
    if (marked_.target() == 0.0f && !marked_.moving()) mark_ = Mark::none;
    if (ui.reducedMotion) {
        lift_.snap(lift_.target());
        fold_.snap(fold_.target());
    }
    if (lift_.step(dt) || fold_.step(dt) || there_.step(dt) || outline_.step(dt)) requestFrame();
    if (folded_ && !fold_.moving() && body_ != nullptr) body_.reset();      // nobody sees it
    if (body_ != nullptr) body_->opacity = 0.45f + 0.55f * on_;
    if (folded_ && link_.isActive()) {
        const auto* v = link_.visuals();
        const float now = v != nullptr ? LedMeter::place(std::max(v->peakL.load(std::memory_order_relaxed), v->peakR.load(std::memory_order_relaxed))) : 0.0f;
        level_ = std::max(now, level_ - static_cast<float>(dt) * 1.4f);
        requestFrame();
    } else if (level_ > 0.0f) {
        level_ = std::max(0.0f, level_ - static_cast<float>(dt) * 1.4f);
        requestFrame();
    }
}

// ------------------------------------------------------------------------------------------ layout
void DeviceCard::resized() {
    layOutTitle();
    if (body_ == nullptr) return;
    // While it folds, the panel keeps its width and is covered from the right.
    const int h = std::max(1, getHeight() - kHeader - kPad);
    const int w = std::max(getWidth() - 2 * kPad, static_cast<int>(std::ceil(bodyWidth_)));
    body_->setBounds(kPad, kHeader, w, h);
}

void DeviceCard::layOutTitle() {
    const int w = getWidth();
    const bool narrow = folded_;
    preset_.setVisible(!narrow);
    menu_.setVisible(!narrow);
    compare_->setVisible(!narrow && static_cast<float>(w) >= std::min(titleNeeds(), kWidestTitle) - 1.0f);
    if (narrow) {
        power_->setBounds((w - 24) / 2, 5, 24, 22);
        return;
    }
    power_->setBounds(4, 4, 22, 22);
    titleX_ = kTitleX;
    int right = w - 4;
    menu_.setBounds(right - 20, 5, 20, 20);
    right -= static_cast<int>(kMenu);
    if (compare_->isVisible()) {
        compare_->setBounds(right - static_cast<int>(kCompare), 6, static_cast<int>(kCompare), 18);
        right -= static_cast<int>(kCompare) + 5;
    }
    const float wish = ui.gfx.text.measure(fonts::strong, title_) + 8.0f, room = static_cast<float>(right) - titleX_;
    const float forPreset = std::clamp(room - wish, kLeastPreset, std::max(kLeastPreset, std::min(190.0f, static_cast<float>(preset_.idealWidth()) + 14.0f)));
    preset_.setBounds(right - juce::roundToInt(forPreset), 5, juce::roundToInt(forPreset), 20);
    titleRoom_ = static_cast<float>(preset_.getX()) - titleX_ - 6.0f;
}

// ----------------------------------------------------------------------------------------- drawing
void DeviceCard::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area();
    const Overdraw room(c, r);
    const float ai = ui.watch != nullptr ? ui.watch->aiGlow(device()) : 0.0f, open = std::clamp(fold_.value(), 0.0f, 1.0f);
    if (there_.linear() < 1.0f) c.setDissolve(leaving_ ? there_.linear() : 1.0f - there_.linear());
    const gfx::ScopedAlpha lifted(c, 1.0f - 0.62f * lift_);

    c.shadow({r.x + 1.0f, r.y + 2.0f, r.w - 2.0f, r.h - 1.0f}, t.panelRadius, 7.0f, t.shadow.fade(0.55f));
    if (ai > 0.0f) c.glow(r, t.panelRadius, 12.0f, t.ai.withAlpha(0.45f * ai * t.glow));
    gfx::BoxStyle face;
    face.fill = t.panelHeader.lighter(0.015f * hover_);
    face.radius = t.panelRadius;
    face.highlight = t.highlight.fade(0.8f);
    c.box(r, face);
    const Color tint = link_.tint.in(t);

    if (open < 1.0f) {
        // Folded: a tile with the picture and the name of the device and a small meter.
        const gfx::ScopedAlpha fade(c, 1.0f - open);
        const float cx = static_cast<float>(kFoldedWidth) / 2.0f;
        const gfx::ScopedClip inside(c, {0.0f, 0.0f, std::min(r.w, static_cast<float>(kFoldedWidth)), r.h});
        c.iconIn(deviceIcon(model()), {0.0f, 32.0f, cx * 2.0f, 28.0f}, 22.0f, t.textFaint.mix(tint, on_));
        const float y = foldedTitle_.draw(c, title_, cx, 66.0f, cx * 2.0f - 8.0f, r.h - 44.0f, t.textDim.mix(t.text, on_));
        const float high = std::min(64.0f, r.h - y - 22.0f);
        if (high > 14.0f) {
            const int lights = static_cast<int>(high / 4.0f);
            for (int i = 0; i < lights; ++i) {
                const float at = static_cast<float>(i) / static_cast<float>(lights);
                const bool lit = level_ > at + 0.001f;
                c.rect({cx - 6.0f, r.h - 10.0f - 4.0f * static_cast<float>(i) - 3.0f, 12.0f, 2.5f}, lit ? (at > 0.92f ? t.meterHigh : at > 0.75f ? t.meterMid : t.meterLow) : t.meterOff);
            }
        }
    }
    if (open > 0.0f) {
        const gfx::ScopedAlpha fade(c, open);
        const bool trouble = status_.state != DeviceState::ready && status_.state != DeviceState::loading;
        c.iconIn(trouble ? "warning" : deviceIcon(model()), {26.0f, 0.0f, 16.0f, static_cast<float>(kHeader)}, 14.0f, trouble ? t.warn : t.textFaint.mix(tint, on_));
        const gfx::ScopedVerbatim literal(c, model().isPlugin());
        if (titleRoom_ > 8.0f) c.textIn(fonts::strong, {titleX_, 0.0f, titleRoom_, static_cast<float>(kHeader)}, title_, t.textDim.mix(t.text, on_));
    }
}

void DeviceCard::drawOver(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area();
    {
        const Overdraw room(c, r);
        const float ai = ui.watch != nullptr ? ui.watch->aiGlow(device()) : 0.0f;
        if (selected_ > 0.01f) c.outline(r, (owner_.hasKeyboard() ? t.accent : t.textFaint).withAlpha(0.9f * selected_), t.panelRadius, 1.5f);
        if (const float light = outline_; light > 0.0f) c.outline(r.inset(-1.0f), t.text.withAlpha(0.8f * light), t.panelRadius + 1.0f, 2.0f);
        if (ai > 0.0f) c.outline(r, t.ai.withAlpha(ai), t.panelRadius, 1.5f);
        if (marked_ > 0.01f) {
            c.glow(r, t.panelRadius, 10.0f, t.ai.withAlpha(0.3f * marked_ * t.glow));
            c.outline(r, t.ai.withAlpha(0.95f * marked_), t.panelRadius, 1.5f);
            if (mark_ == Mark::removed) c.box(r, t.panel.withAlpha(0.62f * marked_), t.panelRadius);
            const std::string text = mark_ == Mark::removed ? ui.tr("AI: remove", "AI 建议移除") : ui.tr("AI: changed", "AI 建议修改");
            const float w = c.measure(fonts::small, text) + 28.0f, y = mark_ == Mark::removed ? r.cy() - 11.0f : r.bottom() - 27.0f;
            if (w < r.w) {
                c.box({r.cx() - w / 2.0f, y, w, 21.0f}, t.ai.fade(marked_), 10.5f);
                c.iconIn("sparkle.fill", {r.cx() - w / 2.0f + 5.0f, y, 14.0f, 21.0f}, 11.0f, t.textOnAccent.fade(marked_));
                c.textIn(fonts::small, {r.cx() - w / 2.0f + 21.0f, y, w, 21.0f}, text, t.textOnAccent.fade(marked_));
            }
        }
    }
    c.setDissolve(0.0f);
}

// ------------------------------------------------------------------------------------------- mouse
void DeviceCard::mouseMove(const juce::MouseEvent& e) { setMouseCursor(onTitle(mouseY(e)) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor); }

void DeviceCard::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    requestFrame();
    owner_.press(*this, e.mods);
    pressed_ = false;
    if (e.mods.isPopupMenu()) {
        showMenu(mouseX(e), mouseY(e));
        return;
    }
    if (!onTitle(mouseY(e))) return;
    if (e.getNumberOfClicks() == 2) {
        if (model().isPlugin() && !folded_) owner_.openPluginWindow(device());
        else owner_.setFolded({device()}, !folded_);
        return;
    }
    pressed_ = true;
}

void DeviceCard::mouseDrag(const juce::MouseEvent& e) {
    if (!pressed_ || ui.overlay == nullptr) return;
    owner_.dragged(e.mods);
    ui.overlay->dragFrom(*this, e, [this] {
        const devices::Ids ids = owner_.actingOn(device());
        DragItem item = chainDrag(ui, ids);
        if (ids.size() == 1) item.label = deviceName(ui, model());     // as in the title
        return item;
    });
}

void DeviceCard::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (std::exchange(pressed_, false) && (ui.overlay == nullptr || ui.overlay->dragging() == nullptr)) owner_.release(*this, e.mods);
}

void DeviceCard::showMenu(float x, float y) {
    if (ui.overlay != nullptr) ui.overlay->showContextMenu(owner_.menuFor(device()), *this, x, y);
}

std::string DeviceCard::hintText() {
    std::string text;
    if (status_.state != DeviceState::ready && !status_.message.empty()) text = deviceTrouble(ui, status_) + " · ";
    else if (link_.spec != nullptr) text = deviceName(ui, model()) + " · ";
    text += folded_ ? ui.tr("Double-click unfolds", "双击展开") : model().isPlugin() ? ui.tr("Double-click on the title opens its window", "双击标题打开插件窗口") : ui.tr("Double-click on the title folds", "双击标题折叠");
    return text + ui.tr(" · Drag to move · ", " · 拖动移动 · ") + shortcutText("alt") + ui.tr("-drag copies · Right-click for more", " 拖动复制 · 右键更多");
}

}  // namespace bitlody::ui
