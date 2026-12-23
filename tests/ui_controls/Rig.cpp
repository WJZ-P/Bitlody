#include "Rig.h"

#include <algorithm>
#include <cmath>

namespace bitlody::testing {

namespace {

// JUCE, the fonts and a session without devices, made once for all tests.
struct Shared {
    gfx::Resources resources;
    Session session{[] {
        SessionOptions o;
        o.openAudioDevice = false;
        o.startServer = false;
        return o;
    }()};
};
std::unique_ptr<Shared> shared;

class Environment final : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;
    void testRunStarting(const Catch::TestRunInfo&) override {
        juce::initialiseJuce_GUI();
        shared = std::make_unique<Shared>();
    }
    void testRunEnded(const Catch::TestRunStats&) override {
        shared.reset();
        juce::shutdownJuce_GUI();
    }
};
CATCH_REGISTER_LISTENER(Environment)

}  // namespace

void FakeOverlay::choose(const std::string& text) {
    const auto at = std::find_if(menu.begin(), menu.end(), [&](const MenuItem& m) { return m.text == text; });
    INFO("menu item " << text);
    REQUIRE(at != menu.end());
    REQUIRE(at->enabled);
    const auto action = at->action;
    close();
    action();
}

bool FakeOverlay::has(const std::string& text) const {
    return std::any_of(menu.begin(), menu.end(), [&](const MenuItem& m) { return m.text == text; });
}

Rig::Rig() : session(shared->session), ui(session, shared->resources), root(ui), overlay(ui), particles(ui), input(ui, root), frames_(ui, root) {
    ui.chinese = false;
    ui.overlay = &overlay;
    ui.particles = &particles;
    root.setBounds(0, 0, 900, 700);
    root.setVisible(true);
    overlay.setInterceptsMouseClicks(false, true);
    particles.setInterceptsMouseClicks(false, false);
    for (View* layer : {static_cast<View*>(&particles), static_cast<View*>(&overlay)}) {
        root.addAndMakeVisible(*layer);
        layer->setBounds(root.getLocalBounds());
        layer->setAlwaysOnTop(true);
    }
    clipboard() = {[this](const std::string& text) { copied = text; }, [this] { return copied; }};
}

Rig::~Rig() {
    ui.overlay = nullptr;
    ui.particles = nullptr;
    clipboard() = {[](const std::string&) {}, [] { return std::string(); }};      // never the one of the system
}

void Rig::remove(const View& view) {
    views.erase(std::remove_if(views.begin(), views.end(), [&](const auto& v) { return v.get() == &view; }), views.end());
    ui.requestFrame();
}

bool Rig::frame(double seconds) {
    now += seconds;
    return frames_.make(now, juce::roundToInt(static_cast<float>(root.getWidth()) * scale), juce::roundToInt(static_cast<float>(root.getHeight()) * scale), scale, list_);
}

void Rig::deliver() { juce::MessageManager::getInstance()->runDispatchLoopUntil(1); }

void Rig::run(double seconds) {
    for (int i = 0, n = static_cast<int>(std::ceil(seconds * 60.0 - 1.0e-6)); i < n; ++i) {
        frame();
        deliver();
    }
}

int Rig::settle() {
    int n = 0;
    for (deliver(); frame(); deliver())
        if (++n > 1200) FAIL("something keeps asking for frames");
    return n;
}

bool Rig::isIdle() {
    deliver();
    return !frame() && !frame();
}

void Rig::press(const View& v, float x, float y, juce::ModifierKeys mods, int clicks) {
    const auto p = toRoot(v, x, y);
    input.press(p.x, p.y, mods, clicks);
}

void Rig::drag(const View& v, float x, float y, juce::ModifierKeys mods) {
    const auto p = toRoot(v, x, y);
    input.drag(p.x, p.y, mods);
}

void Rig::release(const View& v, float x, float y, juce::ModifierKeys mods) {
    const auto p = toRoot(v, x, y);
    input.release(p.x, p.y, mods);
}

void Rig::click(const View& v, float x, float y, juce::ModifierKeys mods, int clicks) {
    const auto p = toRoot(v, x, y);
    input.click(p.x, p.y, mods, clicks);
}

void Rig::hover(const View& v, float x, float y) {
    const auto p = toRoot(v, x, y);
    input.move(p.x, p.y);
}

void Rig::wheel(const View& v, float x, float y, float notches, juce::ModifierKeys mods) {
    const auto p = toRoot(v, x, y);
    input.wheel(p.x, p.y, 0.0f, notches * 120.0f / 256.0f, mods);
}

bool Rig::key(int code, int mods, juce::juce_wchar character) { return input.key(juce::KeyPress(code, juce::ModifierKeys(mods), character)); }

void Rig::type(const std::string& text) {
    for (const auto c : toJuce(text)) input.key(juce::KeyPress(static_cast<int>(juce::CharacterFunctions::toUpperCase(c)), {}, c));
}

}  // namespace bitlody::testing
