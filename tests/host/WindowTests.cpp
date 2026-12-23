// The windows around plug-ins. Nothing of them reaches the screen. Only the last test makes real windows; it is
// hidden, because it needs a desktop: test_host "[window]". They are transparent and leave the keyboard alone.
#include "Support.h"

#include "host/PluginWindow.h"

#include <stdexcept>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// An editor that behaves like those of plug-ins.
class FakeEditor final : public juce::AudioProcessorEditor {
public:
    FakeEditor(juce::AudioProcessor& p, int& counter) : AudioProcessorEditor(p), alive_(counter) {
        ++alive_;
        setSize(300, 200);
    }
    ~FakeEditor() override { --alive_; }
    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff7dc6da)); }

private:
    int& alive_;
};

struct Rig {
    int editors = 0;                    // alive
    FakePlugin* fake = nullptr;
    std::unique_ptr<PluginProcessor> plugin;

    explicit Rig(std::function<juce::AudioProcessorEditor*(FakePlugin&)> make = {}) {
        auto p = std::make_unique<FakePlugin>(FakePlugin::stereoEffect());
        fake = p.get();
        fake->addParameter("a", "Amount");
        fake->addParameter("b", "Balance");
        fake->makeEditor = make ? std::function<juce::AudioProcessorEditor*()>([this, make] { return make(*fake); }) : [this] { return static_cast<juce::AudioProcessorEditor*>(new FakeEditor(*fake, editors)); };
        plugin = host::wrapPlugin(std::move(p));
    }
};

juce::Component* button(PluginWindow& w, const char* title) {
    for (auto* c : w.getChildren())
        if (c->getTitle() == juce::String::fromUTF8(title)) return c;
    return nullptr;
}
void click(PluginWindow& w, const char* title) {
    auto* b = dynamic_cast<juce::Button*>(button(w, title));
    REQUIRE(b != nullptr);
    b->onClick();
    pump(20);
}

PluginWindowOptions named(const char* title) {
    PluginWindowOptions o;
    o.title = title;
    return o;
}

}  // namespace

TEST_CASE("the window fits around the editor of the plug-in") {
    Rig rig;
    PluginWindow window(*rig.plugin, named("Fake"), nullptr);
    CHECK(rig.editors == 1);
    CHECK(window.showsOwnEditor());
    const auto border = window.getContentComponentBorder();
    CHECK(border.getTop() == 25);
    CHECK(window.getWidth() == 300 + border.getLeftAndRight());
    CHECK(window.getHeight() == 200 + border.getTopAndBottom());
    CHECK_FALSE(window.isResizable());

    SECTION("and follows it when it changes its size") {
        window.getContentComponent()->setSize(480, 260);
        CHECK(window.getWidth() == 480 + border.getLeftAndRight());
        CHECK(window.getHeight() == 260 + border.getTopAndBottom());
        CHECK(window.getContentComponent()->getBounds() == juce::Rectangle<int>(border.getLeft(), border.getTop(), 480, 260));
    }
    SECTION("the user cannot change what the plug-in does not allow") {
        auto bounds = window.getBounds();
        window.getConstrainer()->setBoundsForComponent(&window, bounds.withWidth(900).withHeight(900), false, false, true, true);
        CHECK(window.getWidth() == bounds.getWidth());
        CHECK(window.getContentComponent()->getWidth() == 300);
    }
}

TEST_CASE("editors that can be resized are, within their limits") {
    Rig rig([](FakePlugin& p) {
        static int ignored = 0;
        auto* e = new FakeEditor(p, ignored);
        e->setResizable(true, false);
        e->setResizeLimits(200, 100, 600, 400);
        return e;
    });
    PluginWindow window(*rig.plugin, named("Fake"), nullptr);
    CHECK(window.isResizable());
    const auto border = window.getContentComponentBorder();
    CHECK(border.getTop() == 25);
    const auto resize = [&](int w, int h) {
        window.getConstrainer()->setBoundsForComponent(&window, window.getBounds().withSize(w, h), false, false, true, true);
        return window.getContentComponent()->getBounds();
    };
    CHECK(resize(400 + border.getLeftAndRight(), 300 + border.getTopAndBottom()).getWidth() == 400);
    CHECK(resize(2000, 2000).getWidth() == 600);
    CHECK(window.getHeight() == 400 + border.getTopAndBottom());
    CHECK(resize(10, 10).getHeight() == 100);
    CHECK(window.getWidth() == 200 + border.getLeftAndRight());
}

TEST_CASE("plug-ins without an editor of their own show their parameters") {
    SECTION("none") {
        Rig rig([](FakePlugin&) { return nullptr; });
        PluginWindow window(*rig.plugin, named("Fake"), nullptr);
        CHECK_FALSE(window.showsOwnEditor());
        CHECK(dynamic_cast<juce::GenericAudioProcessorEditor*>(window.getContentComponent()) != nullptr);
        window.showOwnEditor(true);
        CHECK_FALSE(window.showsOwnEditor());
        CHECK_FALSE(button(window, "Show all parameters as sliders")->isVisible());     // nothing to switch between
    }
    SECTION("one that fails") {
        Rig rig([](FakePlugin&) -> juce::AudioProcessorEditor* { throw std::runtime_error("no window for you"); });
        PluginWindow window(*rig.plugin, named("Fake"), nullptr);
        CHECK(dynamic_cast<juce::GenericAudioProcessorEditor*>(window.getContentComponent()) != nullptr);
    }
    SECTION("or because the user prefers it") {
        Rig rig;
        PluginWindow window(*rig.plugin, named("Fake"), nullptr);
        click(window, "Show all parameters as sliders");
        CHECK_FALSE(window.showsOwnEditor());
        CHECK(rig.editors == 0);
        CHECK(window.isResizable());
        click(window, "Show all parameters as sliders");
        CHECK(window.showsOwnEditor());
        CHECK(rig.editors == 1);
        CHECK(window.getContentComponent()->getWidth() == 300);
        CHECK_FALSE(window.isResizable());
    }
}

TEST_CASE("keys that a plug-in does not use reach the app") {
    Rig rig;
    PluginWindow window(*rig.plugin, named("Fake"), nullptr);
    std::vector<int> keys;
    window.onKey = [&](const juce::KeyPress& k) { keys.push_back(k.getKeyCode()); return k.isKeyCode(juce::KeyPress::spaceKey); };
    CHECK(window.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK_FALSE(window.keyPressed(juce::KeyPress('a')));
    CHECK(keys == std::vector<int>{juce::KeyPress::spaceKey, 'a'});

    bool closed = false;
    window.onClosed = [&] { closed = true; };
   #if JUCE_MAC
    CHECK(window.keyPressed(juce::KeyPress('w', juce::ModifierKeys::commandModifier, 0)));
   #else
    CHECK(window.keyPressed(juce::KeyPress(juce::KeyPress::F4Key, juce::ModifierKeys::altModifier, 0)));
   #endif
    CHECK_FALSE(closed);        // not while the key is still being handled
    CHECK(pumpUntil([&] { return closed; }));
}

TEST_CASE("a window lets go of its plug-in in time") {
    auto rig = std::make_unique<Rig>();
    auto window = std::make_unique<PluginWindow>(*rig->plugin, named("Fake"), nullptr);
    SECTION("when the plug-in dies first") {
        int closed = 0;
        window->onClosed = [&] {
            ++closed;
            window.reset();     // allowed here
        };
        bool died = false;
        rig->fake->died = &died;
        const auto connection = rig->plugin->closing.connect([&] { CHECK(rig->editors == 0); });        // connected later, called later
        rig->plugin.reset();
        CHECK(died);
        CHECK(window->getContentComponent() == nullptr);
        window->showOwnEditor(false);
        window->open();
        CHECK_FALSE(window->isOnDesktop());
        CHECK(pumpUntil([&] { return window == nullptr; }));
        CHECK(closed == 1);
    }
    SECTION("when the window is deleted first") {
        window.reset();
        CHECK(rig->editors == 0);
        rig.reset();
    }
    SECTION("when it is deleted while it closes") {
        window->onClosed = [] { FAIL_CHECK("it is gone"); };
        window->closeButtonPressed();
        window.reset();
        pump(30);
    }
}

TEST_CASE("the layout of the windows is remembered per device") {
    PluginWindows windows;
    CHECK(windows.layout() == Json::object());
    const Json layout = {{"d3", {{"x", 120}, {"y", -40}, {"pinned", false}, {"own", false}}}, {"d9", {{"x", 5.0}, {"y", 6}}}};
    windows.setLayout(layout);
    CHECK(windows.layout()["d3"] == layout["d3"]);
    CHECK(windows.layout()["d9"] == Json({{"x", 5}, {"y", 6}, {"pinned", true}, {"own", true}}));
    // Whatever is in the file, it must not hurt.
    windows.setLayout({{"d1", 5}, {"t2", {{"x", 1}, {"y", 1}}}, {"d4", {{"x", "a"}, {"y", 1}}}, {"d5", {{"x", 1}}}, {"d6", {{"x", 1e300}, {"y", 2}, {"pinned", 7}}}});
    CHECK(windows.layout().size() == 1);
    CHECK(windows.layout()["d6"]["x"] == 100000);
    CHECK(windows.layout()["d6"]["pinned"] == true);
    windows.setLayout(Json());
    CHECK(windows.layout().empty());
}

#ifdef BITLODY_TEST_SYNTH

TEST_CASE("the editor of a real plug-in opens as often as it is asked for") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    for (int i = 0; i < 3; ++i) {
        PluginWindow window(*synth, named("Synth"), nullptr);
        const auto border = window.getContentComponentBorder();
        CHECK(window.showsOwnEditor());
        CHECK(window.isResizable());
        CHECK(window.getWidth() == 300 + border.getLeftAndRight());
        CHECK(window.getHeight() == 150 + border.getTopAndBottom());
        window.showOwnEditor(false);
        CHECK(dynamic_cast<juce::GenericAudioProcessorEditor*>(window.getContentComponent()) != nullptr);
        window.showOwnEditor(true);
        CHECK(window.showsOwnEditor());
    }
    const auto gain = bench.load("BitlodyTestGain");        // has none
    PluginWindow window(*gain, named("Gain"), nullptr);
    CHECK_FALSE(window.showsOwnEditor());
}

TEST_CASE("plug-in windows on a real desktop", "[.][window]") {
    if (juce::Desktop::getInstance().getDisplays().displays.isEmpty()) SKIP("There is no display.");
   #if JUCE_MAC
    juce::Process::setDockIconVisible(false);
   #endif
    Bench bench;
    auto synth = bench.load("BitlodyTestSynth");
    juce::TopLevelWindow mainWindow("Main", false);
    mainWindow.setBounds(100, 100, 600, 400);
    mainWindow.addToDesktop();
    mainWindow.setAlpha(0.0f);
    mainWindow.setVisible(true);

    PluginWindows windows(&mainWindow);
    int peers = 0;
    std::vector<DeviceId> changes;
    const auto connection = windows.changed.connect([&](DeviceId id) { changes.push_back(id); });
    windows.onNewPeer = [&](juce::ComponentPeer& peer) {
        ++peers;
        peer.setAlpha(0.0f);
    };
    const DeviceId device{7};
    windows.show(device, *synth, named("Synth"), false);
    auto* window = windows.find(device);
    REQUIRE(window != nullptr);
    CHECK(window->isShowing());
    CHECK(peers == 1);
    CHECK(changes == std::vector{device});
    CHECK(mainWindow.getScreenBounds().contains(window->getScreenBounds().getCentre()));
    const auto border = window->getContentComponentBorder();
    const auto inside = [&] { return window->getContentComponent()->getBounds(); };
    pump(200);
    CHECK(window->showsOwnEditor());
    CHECK(inside() == juce::Rectangle<int>(border.getLeft(), border.getTop(), 300, 150));

    // The plug-in may change its size, and has the last word when the user does.
    choose(*synth, "Action", "Grow editor");
    CHECK(playUntil(*synth, [&] { return inside().getWidth() == 480; }));
    CHECK(inside().getHeight() == 240);
    CHECK(window->getWidth() == 480 + border.getLeftAndRight());
    CHECK(window->getHeight() == 240 + border.getTopAndBottom());
    window->getConstrainer()->setBoundsForComponent(window, window->getBounds().withSize(2000, 2000), false, false, true, true);
    pump(100);
    CHECK(inside().getWidth() == 800);
    CHECK(inside().getHeight() == 400);

    // Letting go of the main window makes a new native window; the editor has to survive it.
    window->setPinned(false);
    pump(100);
    CHECK(peers == 2);
    CHECK(window->isShowing());
    CHECK(inside().getWidth() == 800);
    window->showOwnEditor(false);
    pump(100);
    CHECK(window->isShowing());
    CHECK_FALSE(window->showsOwnEditor());
    window->showOwnEditor(true);
    pump(100);
    CHECK(window->showsOwnEditor());
    CHECK(inside().getWidth() == 300);

    // Closed and opened again, it is where it was.
    window->setTopLeftPosition(222, 333);
    window->closeButtonPressed();
    REQUIRE(pumpUntil([&] { return windows.find(device) == nullptr; }));
    CHECK(changes.size() == 2);
    CHECK(windows.layout()["d7"] == Json({{"x", 222}, {"y", 333}, {"pinned", false}, {"own", true}}));
    windows.show(device, *synth, named("Synth"), false);
    window = windows.find(device);
    REQUIRE(window != nullptr);
    CHECK(window->getPosition() == juce::Point<int>(222, 333));
    CHECK_FALSE(window->isPinned());
    pump(100);

    // Another plug-in in the same place, while the window is open, and at last none.
    auto other = bench.load("BitlodyTestGain");
    windows.show(device, *other, named("Gain"), false);
    window = windows.find(device);
    REQUIRE(window != nullptr);
    CHECK(window->shows(*other));
    CHECK_FALSE(window->showsOwnEditor());
    CHECK(window->getPosition() == juce::Point<int>(222, 333));
    windows.show(DeviceId{8}, *synth, named("Synth"), false);
    pump(100);
    synth.reset();
    other.reset();
    CHECK(pumpUntil([&] { return windows.find(device) == nullptr && windows.find(DeviceId{8}) == nullptr; }));
}

#endif
