#include "host/PluginWindow.h"

#include "host/Text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <utility>

namespace bitlody {

using namespace host;

#if JUCE_MAC
namespace host { void roundWindowCorners(juce::ComponentPeer& peer, float radius); }     // PluginWindow_mac.mm
#endif

namespace {

constexpr int kBar = 25, kButton = 24;      // the last line of the bar is the edge to the editor
constexpr float kFace = 18.0f;              // visible part of a button
constexpr float kCell = 3.0f;               // squares of the pixel ripple, as in the rest of the interface

float mix(float a, float b, float t) { return a + (b - a) * t; }

// The same pattern as the ripples of the main window (gfx/SoftRenderer.cpp).
float cellHash(int x, int y) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xffffu) / 65536.0f;
}

// A title bar must not end up where nobody can reach it, for example on a monitor that is gone.
juce::Point<int> reachable(juce::Rectangle<int> window) {
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(window);
    if (!display) return window.getPosition();
    const auto area = display->userBounds.getSmallestIntegerContainer();
    constexpr int kGrip = 80;
    return {juce::jlimit(area.getX() + kGrip - window.getWidth(), area.getRight() - kGrip, window.getX()), juce::jlimit(area.getY(), std::max(area.getY(), area.getBottom() - kBar), window.getY())};
}

}  // namespace

juce::String PluginWindowStyle::say(const char* english, const char* zh) const {
    const std::string text = chinese ? zh : english;
    return toJuce(shown ? shown(text) : text);
}

// ------------------------------------------------------------------------------------------- buttons
class PluginWindow::TitleButton final : public juce::Button, private juce::Timer {
public:
    enum class Icon { close, pin, sliders };

    TitleButton(PluginWindow& window, Icon icon) : Button(juce::String()), window_(window), icon_(icon) {
        setWantsKeyboardFocus(false);       // the space bar is for the song
        setMouseClickGrabsKeyboardFocus(false);
    }

    void setOn(bool on, bool animated) {
        setToggleState(on, juce::dontSendNotification);
        if (!animated) on_ = on ? 1.0f : 0.0f;
    }

    void paintButton(juce::Graphics& g, bool, bool) override {
        const auto& style = window_.options_.style;
        const auto face = getLocalBounds().toFloat().withSizeKeepingCentre(kFace, kFace).reduced(press_);
        juce::Path shape;
        shape.addRoundedRectangle(face, style.radius);
        g.setColour(icon_ == Icon::close ? style.danger.withMultipliedAlpha(hover_) : style.raised.withMultipliedAlpha(0.8f * hover_));
        g.fillPath(shape);
        drawRipple(g, shape, face);

        const auto over = icon_ == Icon::close ? style.line : style.text;
        g.setColour(style.textDim.interpolatedWith(over, hover_).interpolatedWith(style.accent, on_));
        drawIcon(g, face.getCentre(), 1.0f - 0.1f * press_);
    }

private:
    void buttonStateChanged() override {
        if (!isTimerRunning()) last_ = juce::Time::getMillisecondCounterHiRes();
        startTimerHz(60);
        window_.repaint(0, 0, window_.getWidth(), kBar);        // the hint in the title bar
    }

    void mouseDown(const juce::MouseEvent& e) override {
        press_ = 1.0f;                      // at once; only the way back takes time
        rippleFrom_ = e.position;
        if (!window_.options_.style.reducedMotion) ripple_ = 0.0f;
        Button::mouseDown(e);
    }

    void timerCallback() override {
        const double now = juce::Time::getMillisecondCounterHiRes();
        const auto dt = static_cast<float>(std::clamp(now - last_, 0.0, 100.0) * 0.001);
        last_ = now;
        // Moves towards the target and arrives in about `seconds`; true while on the way.
        const auto approach = [&](float& value, float target, float seconds) {
            if (value == target) return false;
            value += (target - value) * (window_.options_.style.reducedMotion ? 1.0f : 1.0f - std::exp(-4.5f * dt / seconds));
            if (std::abs(target - value) < 0.01f) value = target;
            return true;
        };
        bool moving = approach(hover_, isOver() || isDown() ? 1.0f : 0.0f, isOver() ? 0.09f : 0.18f);
        moving |= approach(press_, isDown() ? 1.0f : 0.0f, 0.16f);
        moving |= approach(on_, getToggleState() ? 1.0f : 0.0f, 0.18f);
        if (ripple_ < 1.0f) {
            ripple_ = std::min(1.0f, ripple_ + dt / 0.22f);
            moving = true;
        }
        if (moving) repaint();
        else stopTimer();
    }

    // Square pixels spreading from the click, as on the buttons of the main window (ui/controls/Control.cpp).
    void drawRipple(juce::Graphics& g, const juce::Path& shape, juce::Rectangle<float> face) const {
        if (ripple_ >= 1.0f) return;
        const auto from = rippleFrom_ - face.getPosition();
        const float reach = std::hypot(std::max(from.x, kFace - from.x), std::max(from.y, kFace - from.y));
        const float width = std::max(12.0f, reach * 0.6f), out = 1.0f - (1.0f - ripple_) * (1.0f - ripple_), radius = 3.0f + (reach + width) * out;
        const float strength = 0.35f * (1.0f - ripple_ * ripple_);
        const juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(shape);
        constexpr int cells = static_cast<int>(kFace / kCell);
        for (int y = 0; y < cells; ++y)
            for (int x = 0; x < cells; ++x) {
                const float d = std::hypot((static_cast<float>(x) + 0.5f) * kCell - from.x, (static_cast<float>(y) + 0.5f) * kCell - from.y);
                const float v = d > radius ? 0.0f : std::clamp(1.0f - (radius - d) / width, 0.0f, 1.0f);
                if (cellHash(x, y) >= v) continue;
                g.setColour(window_.options_.style.text.withAlpha(strength * mix(0.35f, 1.0f, v)));
                g.fillRect(face.getX() + static_cast<float>(x) * kCell, face.getY() + static_cast<float>(y) * kCell, kCell, kCell);
            }
    }

    void drawIcon(juce::Graphics& g, juce::Point<float> centre, float scale) const {
        juce::Path lines, dots;
        const auto dot = [&](float x, float y, float r) { dots.addEllipse(x - r, y - r, 2.0f * r, 2.0f * r); };
        const auto line = [&](float x1, float y1, float x2, float y2) {
            lines.startNewSubPath(x1, y1);
            lines.lineTo(x2, y2);
        };
        float turn = 0.0f;
        switch (icon_) {
            case Icon::close:
                line(-3.2f, -3.2f, 3.2f, 3.2f);
                line(3.2f, -3.2f, -3.2f, 3.2f);
                break;
            case Icon::pin:             // stands upright when it holds
                dot(0.0f, -2.6f, 2.5f);
                line(0.0f, 0.0f, 0.0f, 5.0f);
                line(-2.6f, 0.9f, 2.6f, 0.9f);
                turn = (1.0f - on_) * 0.7f;
                break;
            case Icon::sliders:
                line(-4.5f, -2.5f, 4.5f, -2.5f);
                line(-4.5f, 2.5f, 4.5f, 2.5f);
                dot(mix(-1.6f, 1.6f, on_), -2.5f, 1.9f);
                dot(mix(1.6f, -1.6f, on_), 2.5f, 1.9f);
                break;
        }
        const auto place = juce::AffineTransform::rotation(turn).scaled(scale).translated(centre);
        g.strokePath(lines, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), place);
        g.fillPath(dots, place);
    }

    PluginWindow& window_;
    const Icon icon_;
    float hover_ = 0.0f, press_ = 0.0f, on_ = 0.0f, ripple_ = 1.0f;
    juce::Point<float> rippleFrom_;
    double last_ = 0.0;
};

// ----------------------------------------------------------------------------------- size and keyboard
// The sizes that the editor allows, plus the title bar.
class PluginWindow::Limits final : public juce::BorderedComponentBoundsConstrainer {
public:
    explicit Limits(PluginWindow& window) : window_(window) {}

    juce::ComponentBoundsConstrainer* getWrappedConstrainer() const override {
        auto* editor = dynamic_cast<juce::AudioProcessorEditor*>(window_.getContentComponent());
        return editor ? editor->getConstrainer() : nullptr;
    }
    juce::BorderSize<int> getAdditionalBorder() const override {
        juce::BorderSize<int> frame;
        if (const auto* peer = window_.getPeer())
            if (const auto native = peer->getFrameSizeIfPresent()) frame = *native;
        return frame.addedTo(window_.getContentComponentBorder());
    }
    void checkBounds(juce::Rectangle<int>& bounds, const juce::Rectangle<int>& before, const juce::Rectangle<int>& screen, bool top, bool left, bool bottom, bool right) override {
        // When the plug-in has changed its size, that is the only right one.
        if (!fromEditor.isEmpty()) bounds = getAdditionalBorder().addedTo(fromEditor).withPosition(before.getPosition());
        else if (!window_.isResizable()) bounds = before.withPosition(bounds.getPosition());
        else BorderedComponentBoundsConstrainer::checkBounds(bounds, before, screen, top, left, bottom, right);
    }

    juce::Rectangle<int> fromEditor;

private:
    PluginWindow& window_;
};

// JUCE's component around a VST3 editor claims every key, whether the plug-in uses it or not. A listener is asked before it.
class PluginWindow::Keys final : public juce::KeyListener {
public:
    explicit Keys(PluginWindow& window) : window_(window) {}
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override { return window_.handleKey(key); }

private:
    PluginWindow& window_;
};

// ------------------------------------------------------------------------------- the list of sliders
class PluginWindow::Look final : public juce::LookAndFeel_V4 {
public:
    explicit Look(const PluginWindowOptions& options) : style_(options.style) {}

    void refresh() {
        const auto& s = style_;
        setColourScheme({s.panel, s.inset, s.inset, s.line, s.text, s.raised, s.line, s.accent, s.text});
        setColour(juce::Slider::thumbColourId, s.text);
        setColour(juce::ScrollBar::thumbColourId, s.raised);
    }

    void drawResizableFrame(juce::Graphics&, int, int, const juce::BorderSize<int>&) override {}   // the title bar reaches to the edge

    void drawLabel(juce::Graphics& g, juce::Label& label) override {
        // JUCE puts the values of its list into boxes. Soft fields fit in better.
        if (label.isColourSpecified(juce::Label::outlineColourId)) {
            g.setColour(style_.inset);
            g.fillRoundedRectangle(label.getLocalBounds().toFloat().reduced(1.0f), style_.radius);
        }
        g.setColour(label.findColour(juce::Label::textColourId));
        g.setFont(getLabelFont(label));
        g.drawFittedText(label.getText(), getLabelBorderSize(label).subtractedFrom(label.getLocalBounds()), label.getJustificationType(), 1, label.getMinimumHorizontalScale());
    }

    juce::Font getLabelFont(juce::Label&) override { return style_.font; }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return style_.font; }
    juce::Font getComboBoxFont(juce::ComboBox&) override { return style_.font; }
    juce::Font getPopupMenuFont() override { return style_.font; }

private:
    const PluginWindowStyle& style_;
};

// -------------------------------------------------------------------------------------------- window
PluginWindow::PluginWindow(PluginProcessor& plugin, PluginWindowOptions options, juce::Component* mainWindow)
    : DocumentWindow(toJuce(options.title), options.style.bar, 0, false), plugin_(&plugin), options_(std::move(options)), mainWindow_(mainWindow),
      look_(std::make_unique<Look>(options_)), limits_(std::make_unique<Limits>(*this)), keys_(std::make_unique<Keys>(*this)) {
    setLookAndFeel(look_.get());
    setUsingNativeTitleBar(false);
    setTitleBarHeight(kBar);
    setConstrainer(limits_.get());
    const auto add = [this](std::unique_ptr<TitleButton>& button, TitleButton::Icon icon, std::function<void()> action) {
        button = std::make_unique<TitleButton>(*this, icon);
        // Later, because all of them take apart what the click has come through.
        button->onClick = [self = SafePointer<PluginWindow>(this), action = std::move(action)] {
            juce::MessageManager::callAsync([self, action] { if (self != nullptr) action(); });
        };
        Component::addAndMakeVisible(*button);      // ResizableWindow only expects a content component
    };
    add(close_, TitleButton::Icon::close, [this] { closeButtonPressed(); });
    add(pin_, TitleButton::Icon::pin, [this] { setPinned(!isPinned()); });
    add(sliders_, TitleButton::Icon::sliders, [this] { showOwnEditor(!showsOwnEditor()); });
    pin_->setOn(options_.pinned, false);
    pin_->setVisible(mainWindow != nullptr);
    if (options_.pinned) setAssociatedComponent(mainWindow);

    setStyle(options_.style);
    createEditor();
    pluginDies_ = plugin.closing.connect([this] {
        removeEditor();
        plugin_ = nullptr;
        closeButtonPressed();
    });
}

PluginWindow::~PluginWindow() {
    pluginDies_.disconnect();
    removeEditor();
    removeFromDesktop();        // the native window asks our Limits, which die before the base class
    setLookAndFeel(nullptr);
}

void PluginWindow::open(bool focus) {
    if (closing_ || !plugin_) return;
    if (!isOnDesktop()) {
        place();
        addToDesktop();
    }
    setVisible(true);
    toFront(focus);
}

void PluginWindow::place() {
    if (options_.position) {
        setTopLeftPosition(reachable({options_.position->x, options_.position->y, getWidth(), getHeight()}));
        return;
    }
    // In the middle of the main window, but not exactly on top of another one.
    const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const auto area = mainWindow_ != nullptr && mainWindow_->isShowing() ? mainWindow_->getScreenBounds() : display ? display->userBounds.getSmallestIntegerContainer() : juce::Rectangle<int>(0, 0, 1280, 720);
    auto spot = juce::Rectangle<int>(getWidth(), getHeight()).withCentre(area.getCentre()).getPosition();
    const auto taken = [&] {
        for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
            if (const auto* w = juce::TopLevelWindow::getTopLevelWindow(i); w != this && w->isVisible() && w->getPosition() == spot) return true;
        return false;
    };
    for (int i = 0; i < 12 && taken(); ++i) spot += juce::Point<int>(kBar, kBar);
    setTopLeftPosition(reachable({spot.x, spot.y, getWidth(), getHeight()}));
}

void PluginWindow::createEditor() {
    auto& processor = plugin_->instance();
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    if (options_.ownEditor && hasOwnEditor_) {
        try {
            editor.reset(processor.createEditorAndMakeActive());
        } catch (...) {
            // The list of sliders will do.
        }
        hasOwnEditor_ = editor != nullptr;
    }
    options_.ownEditor = editor != nullptr;
    if (!editor) {
        editor = std::make_unique<juce::GenericAudioProcessorEditor>(processor);
        editor->setResizeLimits(260, 120, 1200, 4000);
    }
    editor->addKeyListener(keys_.get());
    if (editor->isResizable() != isResizable()) setResizable(editor->isResizable(), false);        // makes a new native window
    setContentOwned(editor.release(), true);
    sliders_->setVisible(hasOwnEditor_);
    sliders_->setOn(!options_.ownEditor, isOnDesktop());
    resized();
}

void PluginWindow::removeEditor() {
    if (auto* editor = dynamic_cast<juce::AudioProcessorEditor*>(getContentComponent())) {
        editor->removeKeyListener(keys_.get());
        editor->processor.editorBeingDeleted(editor);       // or it would never make another one
    }
    clearContentComponent();
}

void PluginWindow::showOwnEditor(bool own) {
    if (!plugin_ || own == options_.ownEditor || (own && !hasOwnEditor_)) return;
    removeEditor();
    options_.ownEditor = own;
    createEditor();
}

void PluginWindow::setPinned(bool pinned) {
    if (pinned == options_.pinned) return;
    options_.pinned = pinned;
    pin_->setOn(pinned, true);
    setAssociatedComponent(pinned ? mainWindow_.getComponent() : nullptr);      // makes a new native window
}

void PluginWindow::setTitle(const std::string& title, const std::string& subtitle) {
    options_.title = title;
    options_.subtitle = subtitle;
    setName(toJuce(title));
    repaint();
}

void PluginWindow::setStyle(const PluginWindowStyle& style) {
    options_.style = style;
    setBackgroundColour(style.bar);
    look_->refresh();
    const auto name = [&](TitleButton& b, const char* en, const char* zh) { b.setTitle(style.say(en, zh)); };
    name(*close_, "Close", "关闭");
    name(*pin_, "Keep above the main window", "固定在主窗口之上");
    name(*sliders_, "Show all parameters as sliders", "用滑块显示全部参数");
    sendLookAndFeelChange();
    repaint();
}

void PluginWindow::closeButtonPressed() {
    if (std::exchange(closing_, true)) return;
    setVisible(false);
    // Whoever owns the window will delete it, and we may be deep inside of it, or of the plug-in.
    juce::MessageManager::callAsync([self = SafePointer<PluginWindow>(this)] {
        if (self == nullptr || !self->onClosed) return;
        const auto closed = self->onClosed;     // outlives the window
        closed();
    });
}

// ---- Painting
juce::String PluginWindow::hint() const {
    const auto say = [this](const char* english, const char* zh) { return options_.style.say(english, zh); };
    if (close_->isOver()) return say("Close", "关闭");
    if (pin_->isOver()) return options_.pinned ? say("Stays above the main window", "已固定在主窗口之上") : say("Keep above the main window", "固定在主窗口之上");
    if (sliders_->isOver()) return options_.ownEditor ? say("Show all parameters as sliders", "用滑块显示全部参数") : say("Show the plug-in's own interface", "显示插件自己的界面");
    return {};
}

void PluginWindow::paint(juce::Graphics& g) {
    const auto& style = options_.style;
    const bool active = isActiveWindow();
    g.fillAll(active ? style.bar : style.barInactive);
    g.setColour(style.line);
    g.fillRect(0, kBar - 1, getWidth(), 1);

    auto area = juce::Rectangle<int>(0, 0, getWidth(), kBar - 1).toFloat();
    if (close_->getX() < getWidth() / 2) area.removeFromLeft(static_cast<float>(close_->getRight()) + 2.0f);
    else area.removeFromLeft(9.0f);
    float right = area.getRight() - 6.0f;
    for (const auto* b : {close_.get(), pin_.get(), sliders_.get()})
        if (b->isVisible() && b->getX() > static_cast<int>(area.getX())) right = std::min(right, static_cast<float>(b->getX()) - 4.0f);
    area.setRight(std::max(area.getX(), right));

    if (options_.colour.getAlpha() > 0) {
        g.setColour(options_.colour.withMultipliedAlpha(active ? 1.0f : 0.6f));
        g.fillEllipse(area.removeFromLeft(8.0f).withSizeKeepingCentre(8.0f, 8.0f));
        area.removeFromLeft(7.0f);
    }
    g.setFont(style.font);
    if (const auto text = hint(); text.isNotEmpty()) {
        g.setColour(style.textDim);
        g.drawText(text, area, juce::Justification::centredLeft, true);
        return;
    }
    g.setColour(active ? style.text : style.textDim);
    const auto title = toJuce(options_.title);
    g.drawText(title, area, juce::Justification::centredLeft, true);
    area.removeFromLeft(juce::GlyphArrangement::getStringWidth(style.font, title) + 8.0f);
    if (options_.subtitle.empty() || area.getWidth() < 16.0f) return;
    g.setColour(style.textDim.withMultipliedAlpha(active ? 1.0f : 0.7f));
    g.drawText(toJuce(options_.subtitle), area, juce::Justification::centredLeft, true);
}

// ---- What JUCE tells us
void PluginWindow::resized() {
    DocumentWindow::resized();
    if (!close_ || !pin_ || !sliders_) return;      // still being built
    int right = getWidth() - 2;
   #if JUCE_MAC
    close_->setBounds(2, 0, kButton, kBar - 1);
   #else
    close_->setBounds(right -= kButton, 0, kButton, kBar - 1);
   #endif
    if (pin_->isVisible()) pin_->setBounds(right -= kButton, 0, kButton, kBar - 1);
    if (sliders_->isVisible()) sliders_->setBounds(right -= kButton, 0, kButton, kBar - 1);
}

juce::BorderSize<int> PluginWindow::getContentComponentBorder() const {
    const int frame = isResizable() ? 4 : 1;        // the wide one is there to be dragged
    return {kBar, frame, frame, frame};
}

void PluginWindow::childBoundsChanged(juce::Component* child) {
    if (child == nullptr || child != getContentComponent()) return;
    const juce::ScopedValueSetter<juce::Rectangle<int>> scope(limits_->fromEditor, child->getLocalBounds());
    DocumentWindow::childBoundsChanged(child);
}

void PluginWindow::parentHierarchyChanged() {
    DocumentWindow::parentHierarchyChanged();
    auto* peer = getPeer();
    if (!peer || peer->getUniqueID() == knownPeer_) return;
    knownPeer_ = peer->getUniqueID();
   #if JUCE_MAC
    roundWindowCorners(*peer, 8.0f);
   #endif
    if (onNewPeer) onNewPeer(*peer);
}

void PluginWindow::activeWindowStatusChanged() {
    DocumentWindow::activeWindowStatusChanged();
    repaint();
}

// On Windows. JUCE makes the upper edge of every title bar a handle for resizing, also when the size is fixed.
juce::Component::WindowControlKind PluginWindow::findControlAtPoint(juce::Point<float> point) const {
    const auto kind = DocumentWindow::findControlAtPoint(point);
    if (isResizable() || kind < WindowControlKind::sizeTop) return kind;
    for (const auto* b : {close_.get(), pin_.get(), sliders_.get()})
        if (b->isVisible() && b->getBounds().toFloat().contains(point)) return WindowControlKind::client;
    return WindowControlKind::caption;
}

// Keys for the editor have been to Keys already.
bool PluginWindow::keyPressed(const juce::KeyPress& key) {
    const auto* editor = getContentComponent();
    return !(editor && editor->hasKeyboardFocus(true)) && handleKey(key);
}

bool PluginWindow::handleKey(const juce::KeyPress& key) {
   #if JUCE_MAC
    const bool close = key == juce::KeyPress('w', juce::ModifierKeys::commandModifier, 0);
   #else
    const bool close = key == juce::KeyPress('w', juce::ModifierKeys::ctrlModifier, 0) || key == juce::KeyPress(juce::KeyPress::F4Key, juce::ModifierKeys::altModifier, 0);
   #endif
    if (close) {
        closeButtonPressed();
        return true;
    }
    return onKey && onKey(key);
}

// --------------------------------------------------------------------------------------- all windows
void PluginWindows::show(DeviceId device, PluginProcessor& plugin, PluginWindowOptions options, bool focus) {
    if (auto* open = find(device)) {
        if (open->shows(plugin)) {
            open->open(focus);
            return;
        }
        places_[device] = placeOf(*open);
        windows_.erase(device);
    }
    if (const auto it = places_.find(device); it != places_.end()) {
        options.position = it->second.position;
        options.pinned = it->second.pinned;
        options.ownEditor = it->second.ownEditor;
    }
    auto window = std::make_unique<PluginWindow>(plugin, std::move(options), mainWindow_.getComponent());
    window->onKey = onKey;
    window->onNewPeer = onNewPeer;
    window->onClosed = [this, device] { close(device); };
    auto* const opened = window.get();
    windows_[device] = std::move(window);
    opened->open(focus);
    changed(device);
}

void PluginWindows::close(DeviceId device) {
    const auto it = windows_.find(device);
    if (it == windows_.end()) return;
    places_[device] = placeOf(*it->second);
    windows_.erase(it);
    changed(device);
}

void PluginWindows::closeAll() {
    while (!windows_.empty()) close(windows_.begin()->first);
}

PluginWindow* PluginWindows::find(DeviceId device) const {
    const auto it = windows_.find(device);
    return it != windows_.end() ? it->second.get() : nullptr;
}

void PluginWindows::setStyle(const PluginWindowStyle& style) {
    for (const auto& [device, window] : windows_) window->setStyle(style);
}

Json PluginWindows::layout() const {
    auto places = places_;
    for (const auto& [device, window] : windows_) places[device] = placeOf(*window);
    Json out = Json::object();
    for (const auto& [device, p] : places) out[device.str()] = {{"x", p.position.x}, {"y", p.position.y}, {"pinned", p.pinned}, {"own", p.ownEditor}};
    return out;
}

void PluginWindows::setLayout(const Json& layout) {
    places_.clear();
    if (!layout.is_object()) return;
    for (const auto& [key, j] : layout.items()) {
        const auto device = DeviceId::parse(key);
        if (!device || !j.is_object()) continue;
        const auto number = [&j = j](const char* name) -> std::optional<int> {
            const auto it = j.find(name);
            if (it == j.end() || !it->is_number()) return std::nullopt;
            return static_cast<int>(std::clamp(it->get<double>(), -100000.0, 100000.0));
        };
        const auto flag = [&j = j](const char* name) {
            const auto it = j.find(name);
            return it == j.end() || !it->is_boolean() || it->get<bool>();
        };
        if (const auto x = number("x"), y = number("y"); x && y) places_[*device] = {{*x, *y}, flag("pinned"), flag("own")};
    }
}

}  // namespace bitlody
