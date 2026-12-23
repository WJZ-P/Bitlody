#include "ui/devices/ParamControls.h"

#include "ui/Overlay.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numbers>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

// -------------------------------------------------------------------------------------------- knob
ParamKnob::ParamKnob(DeviceLink& link, Param param, Caption text)
    : Knob(link.ui, param.spec()), link_(link), param_(param), song_(*this, link.track, param.ref()) {
    radius = cell::kKnobRadius;
    label = std::move(text);
    tint = link.tint;
    id = "device." + link.id.str() + "." + param.spec().id;
}

void ParamKnob::tick(double dt) {
    if (std::exchange(seen_, link_.revision()) != link_.revision()) {
        tint = link_.tint;
        song_.update();
    }
    Knob::tick(dt);
}

void ParamKnob::drawOver(Canvas& c) {
    const auto wanted = param_.proposed();
    if (!wanted) return;
    const Overdraw room(c, area());
    const float x = area().cx(), y = cell::centre(area().h), r = radius + 2.5f;
    const auto degrees = [&](double v) { return -135.0f + 270.0f * static_cast<float>(param_.spec().toNormal(v)); };
    const float from = degrees(param_.value()), to = degrees(*wanted), a = to * std::numbers::pi_v<float> / 180.0f;
    if (std::abs(to - from) > 1.0f) c.ring(x, y, r, 1.6f, std::min(from, to), std::max(from, to), theme().ai.withAlpha(0.8f));
    c.glow({x + std::sin(a) * r - 2.0f, y - std::cos(a) * r - 2.0f, 4.0f, 4.0f}, 2.0f, 5.0f, theme().ai.withAlpha(0.7f * theme().glow));
    c.circle(x + std::sin(a) * r, y - std::cos(a) * r, 2.6f, theme().ai);
}

void ParamKnob::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isAltDown()) Knob::mouseWheelMove(e, wheel);
    else View::mouseWheelMove(e, wheel);
}

// ------------------------------------------------------------------------------------------ slider
ParamSlider::ParamSlider(DeviceLink& link, Param param) : Slider(link.ui, param.spec()), link_(link), song_(*this, link.track, param.ref()) {
    gripRadius = 4.5f;
    tint = link.tint;
    id = "device." + link.id.str() + "." + param.spec().id;
}

void ParamSlider::tick(double dt) {
    if (std::exchange(seen_, link_.revision()) != link_.revision()) {
        tint = link_.tint;
        song_.update();
    }
    Slider::tick(dt);
}

void ParamSlider::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isAltDown()) Slider::mouseWheelMove(e, wheel);
    else View::mouseWheelMove(e, wheel);
}

// ------------------------------------------------------------------------------------------- proxy
ParamProxy::ParamProxy(DeviceLink& link, Param param) : link_(link), param_(param), knob_(link.ui, param.spec()), song_(knob_, link.track, param.ref()) { knob_.showsBubble = false; }

bool ParamProxy::update() {
    if (std::exchange(seen_, link_.revision()) == link_.revision()) return false;
    song_.update();
    learning_ = link_.ui.session.midiMapper().learning() == MidiMapper::Target{link_.track, param_.ref()};
    return true;
}

std::optional<int> ParamProxy::proposed() const {
    const auto v = param_.proposed();
    return v ? std::optional<int>(static_cast<int>(std::lround(*v))) : std::nullopt;
}

Caption ParamProxy::tip() const {
    const auto& s = param_.spec();
    const std::string help = s.help.empty() ? std::string() : "\n" + s.help;
    return {s.name + help, (s.nameZh.empty() ? s.name : s.nameZh) + help};
}

void ParamProxy::showMenu(View& owner, float x, float y) {
    if (link_.ui.overlay == nullptr) return;
    const auto& s = param_.spec();
    std::vector<MenuItem> items;
    MenuItem reset;
    reset.text = link_.ui.tr("Reset to ", "复位到 ") + s.format(s.def, link_.ui.chinese);
    reset.icon = "arrow-counter-clockwise";
    reset.enabled = param_.value() != s.def;
    reset.action = [safe = juce::Component::SafePointer<Knob>(&knob_)] { if (safe != nullptr) safe->reset(); };
    items.push_back(std::move(reset));
    if (knob_.onMenuItems) knob_.onMenuItems(items);
    link_.ui.overlay->showContextMenu(std::move(items), owner, x, y);
}

void ParamProxy::drawMarks(Canvas& c, RectF r, float radius) const {
    const Theme& t = *link_.ui.theme;
    if (learning_) {
        const float beat = link_.ui.reducedMotion ? 1.0f : 0.5f - 0.5f * static_cast<float>(std::cos(c.time * 2.0 * std::numbers::pi * 1.4));
        c.outline(r.inset(-1.5f), t.accent.withAlpha(0.5f + 0.5f * beat), radius + 1.5f, 1.5f);
        link_.ui.requestFrame();
    } else if (param_.proposed()) {
        c.outline(r.inset(-1.5f), t.ai.withAlpha(0.9f), radius + 1.5f, 1.5f);
    }
    if (param_.isAutomated()) c.circle(r.right() - 1.0f, r.y + 1.0f, 2.4f, link_.tint.in(t), t.lcd, 1.0f);
}

// -------------------------------------------------------------------------------------------- cell
ParamCell::ParamCell(DeviceLink& link, Param param, Caption label) : View(link.ui), link_(link), proxy_(link, param), label_(std::move(label)) {
    if (label_.empty()) label_ = {param.spec().name, param.spec().nameZh};
    setInterceptsMouseClicks(false, true);
}

void ParamCell::attach(Control& control) {
    control_ = &control;
    control.id = "device." + link_.id.str() + "." + proxy_.param().spec().id;
    control.setTip(proxy_.tip());
    control.onMenu = [this](float x, float y) { proxy_.showMenu(*control_, x, y); };
    addAndMakeVisible(control);
    show();
}

void ParamCell::tick(double) {
    if (!proxy_.update()) return;
    show();
    requestFrame();
}

void ParamCell::draw(Canvas& c) {
    const float y = cell::labelTop(area().h);
    c.text(fonts::tiny, area().cx(), y + (12.0f + gfx::TextEngine::capHeight(fonts::tiny)) / 2.0f, ui.gfx.text.elide(fonts::tiny, label_.in(ui), area().w + 4.0f), theme().textDim, Align::center);
}

void ParamCell::drawOver(Canvas& c) {
    if (control_ == nullptr) return;
    const Overdraw room(c, area());
    const auto b = control_->getBounds().toFloat();
    proxy_.drawMarks(c, {b.getX(), b.getY(), b.getWidth(), b.getHeight()}, paint::radius(theme(), b.getHeight()));
}

// ------------------------------------------------------------------------------------------ choice
ParamChoice::ParamChoice(DeviceLink& link, Param param, Caption label) : ParamCell(link, param, std::move(label)), dropdown_(link.ui, Dropdown::optionsOf(param.spec()), param.choice()) {
    dropdown_.onChange = [this](int i) { proxy_.set(i); };
    attach(dropdown_);
}

void ParamChoice::resized() {
    const int h = 22;
    dropdown_.setBounds(2, juce::roundToInt(cell::centre(area().h)) - h / 2, getWidth() - 4, h);
}

// ------------------------------------------------------------------------------------------ switch
ParamSwitch::ParamSwitch(DeviceLink& link, Param param, Caption label) : ParamCell(link, param, std::move(label)), switch_(link.ui) {
    switch_.tint = link.tint;
    switch_.onToggle = [this](bool on) { proxy_.set(on ? 1.0 : 0.0); };
    attach(switch_);
}

void ParamSwitch::resized() {
    const int w = std::min(getWidth(), switch_.idealWidth()), h = 22;
    switch_.setBounds((getWidth() - w) / 2, juce::roundToInt(cell::centre(area().h)) - h / 2, w, h);
}

// ---------------------------------------------------------------------------------------- segments
Segmented::Item wordSegment(Caption text) {
    Segmented::Item item;
    item.text = std::move(text);
    return item;
}

Segmented::Item pictureSegment(std::string icon, Caption tip) {
    Segmented::Item item;
    item.icon = std::move(icon);
    item.tip = std::move(tip);
    return item;
}

std::vector<Segmented::Item> ParamSegments::itemsOf(const ParamSpec& spec, const std::vector<Caption>& texts) {
    std::vector<Segmented::Item> items;
    for (std::size_t i = 0; i < spec.choices.size(); ++i) {
        const Caption name{spec.choices[i], i < spec.choicesZh.size() ? spec.choicesZh[i] : spec.choices[i]};
        Segmented::Item item;
        item.id = spec.choices[i];
        item.tip = name;
        if (i >= texts.size()) item.text = name;
        else if (texts[i].en.rfind('@', 0) == 0) item.icon = texts[i].en.substr(1);
        else item.text = texts[i];
        items.push_back(std::move(item));
    }
    return items;
}

ParamSegments::ParamSegments(DeviceLink& link, Param param, std::vector<Caption> texts, Caption label, bool showsLabel)
    : ParamCell(link, param, std::move(label)), segments_(link.ui, itemsOf(param.spec(), texts), param.choice()), showsLabel_(showsLabel) {
    segments_.tint = link.tint;
    segments_.onChange = [this](int i) { proxy_.set(i); };
    attach(segments_);
    segments_.setTip({});                               // every segment has its own
}

void ParamSegments::resized() {
    const int h = std::min(getHeight(), 24);
    segments_.setBounds(2, showsLabel_ ? juce::roundToInt(cell::centre(area().h)) - h / 2 : (getHeight() - h) / 2, getWidth() - 4, h);
}

void ParamSegments::draw(Canvas& c) {
    if (showsLabel_) ParamCell::draw(c);
}

// ------------------------------------------------------------------------------------- in the title
ParamTitleChoice::ParamTitleChoice(DeviceLink& link, Param param) : View(link.ui), proxy_(link, param), list_(link.ui, Dropdown::optionsOf(param.spec()), param.choice()) {
    setInterceptsMouseClicks(false, true);
    list_.flat = true;
    list_.onChange = [this](int i) { proxy_.set(i); };
    list_.onMenu = [this](float x, float y) { proxy_.showMenu(list_, x, y); };
    list_.setTip(proxy_.tip());
    list_.id = "device." + link.id.str() + "." + param.spec().id;
    addAndMakeVisible(list_);
}

void ParamTitleChoice::tick(double) {
    if (!proxy_.update()) return;
    list_.setIndex(proxy_.shown());
    requestFrame();
}

void ParamTitleChoice::drawOver(Canvas& c) {
    const Overdraw room(c, area());
    proxy_.drawMarks(c, area(), theme().controlRadius);
}

// ------------------------------------------------------------------------------------------ either
EitherCell::EitherCell(UiContext& context, std::unique_ptr<View> first, std::unique_ptr<View> second, std::function<bool()> showsFirst)
    : View(context), first_(std::move(first)), second_(std::move(second)), showsFirst_(std::move(showsFirst)), showing_(showsFirst_()) {
    setInterceptsMouseClicks(false, true);
    addChildComponent(*first_);
    addChildComponent(*second_);
    first_->setVisible(showing_);
    second_->setVisible(!showing_);
}

void EitherCell::resized() {
    first_->setBounds(getLocalBounds());
    second_->setBounds(getLocalBounds());
}

void EitherCell::tick(double dt) {
    if (const bool wanted = showsFirst_(); wanted != showing_) {
        showing_ = wanted;
        swap_.restart();
        first_->setVisible(showing_);
        second_->setVisible(!showing_);
        requestFrame();
    }
    if (ui.reducedMotion) swap_.finish();
    else if (swap_.step(dt)) requestFrame();
    View& now = showing_ ? *first_ : *second_;
    now.opacity = swap_.easeOut();
    now.slideY = (1.0f - swap_.easeOut()) * (showing_ ? -6.0f : 6.0f);
}

// ------------------------------------------------------------------------------------- synced rate
SyncedRate::SyncedRate(DeviceLink& link, Param sync, Param notes, Param free, Caption label)
    : View(link.ui), proxy_(link, sync), rate_(link.ui, std::make_unique<ParamChoice>(link, notes, label), std::make_unique<ParamKnob>(link, free, label), [sync] { return sync.on(); }),
      button_(link.ui, "music-note", {}, Button::Look::flat) {
    setInterceptsMouseClicks(false, true);
    button_.toggles = true;
    button_.iconSize = 12.0f;
    button_.tint = link.tint;
    button_.setTip({"Follow the tempo", "跟随速度"});
    button_.id = "device." + link.id.str() + "." + sync.spec().id;
    button_.onToggle = [this](bool on) { proxy_.set(on ? 1.0 : 0.0); };
    button_.onMenu = [this](float x, float y) { proxy_.showMenu(button_, x, y); };
    addAndMakeVisible(rate_);
    addAndMakeVisible(button_);
}

void SyncedRate::resized() {
    const int w = 18, h = 18;
    button_.setBounds(0, juce::roundToInt(cell::centre(area().h)) - h / 2, w, h);
    rate_.setBounds(getLocalBounds().withTrimmedLeft(w - 2));
}

void SyncedRate::tick(double) {
    if (!proxy_.update()) return;
    button_.setOn(proxy_.shown() != 0);
    requestFrame();
}

}  // namespace bitlody::ui
