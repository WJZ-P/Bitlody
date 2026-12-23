#include "Rig.h"

#include "ui/overlay/Shortcuts.h"

#include <algorithm>

namespace bitlody::testing {

namespace {

std::unique_ptr<gfx::Resources> shared;

// JUCE lives as long as the test program, and so do the fonts that depend on it.
class Environment final : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;
    void testRunStarting(const Catch::TestRunInfo&) override { juce::initialiseJuce_GUI(); }
    void testRunEnded(const Catch::TestRunStats&) override {
        shared.reset();
        juce::shutdownJuce_GUI();
    }
};
CATCH_REGISTER_LISTENER(Environment)

SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

}  // namespace

gfx::Resources& resources() {
    if (shared == nullptr) shared = std::make_unique<gfx::Resources>();
    return *shared;
}

Rig::Rig(int width, int height) : session(quiet()), ui(session, resources()), root(ui, "root") {
    ui.chinese = false;
    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    layer = std::make_unique<OverlayLayer>(ui, root);
    layer->attach();
    frames = std::make_unique<FrameMaker>(ui, root);
    input = std::make_unique<InputSimulator>(ui, root);
    session.ui.toast = [this](const std::string& text, const std::string&) { toasts.push_back(text); };
    settle();
}

Rig::~Rig() { session.ui.toast = nullptr; }

bool Rig::frame(double seconds) {
    now += seconds;
    return frames->make(now, root.getWidth(), root.getHeight(), 1.0f, list_);
}

void Rig::run(double seconds) {
    for (int i = 0, n = static_cast<int>(std::ceil(seconds * 60.0)); i < n; ++i) {
        ui.requestFrame();
        frame();
    }
}

int Rig::settle() {
    int n = 0;
    while (frame()) {
        ++n;
        if (n > 600) FAIL("something keeps asking for frames");
    }
    return n;
}

void Rig::sleepUntilDue() {
    const double seconds = overlay().wait();
    REQUIRE(seconds >= 0.0);
    now += seconds;
    ui.requestFrame();
    frame(0.0);
}

void Rig::remove(View& view) {
    const auto it = std::find_if(views.begin(), views.end(), [&](const auto& v) { return v.get() == &view; });
    REQUIRE(it != views.end());
    views.erase(it);
    ui.requestFrame();                      // whoever takes something out of the window does that
}

void Rig::command(const std::string& name, const std::string& title, const std::string& titleZh, std::vector<CommandParam> params, bool palette) {
    Command c;
    c.name = name;
    c.title = title;
    c.titleZh = titleZh;
    c.description = title;
    c.kind = CommandKind::control;
    c.params = std::move(params);
    c.palette = palette;
    c.run = [this, name](CommandContext&, const Args& args) {
        commandsRun.emplace_back(name, args.all());
        return success();
    };
    session.commands().add(std::move(c));
}

RectF Rig::where(const std::string& id) const {
    const View* view = find(id);
    INFO("view " << id);
    REQUIRE(view != nullptr);
    return view->areaIn(root);
}

bool Rig::key(const std::string& description) {
    const auto k = KeyCombo::parse(description);
    REQUIRE(k.has_value());
    int mods = 0;
    if (k->main) mods |= juce::ModifierKeys::commandModifier;
    if (k->shift) mods |= juce::ModifierKeys::shiftModifier;
    if (k->alt) mods |= juce::ModifierKeys::altModifier;
    return input->key(juce::KeyPress(k->code, juce::ModifierKeys(mods), description == "space" ? ' ' : static_cast<juce::juce_wchar>(0)));
}

void Rig::type(const std::string& characters) {
    for (const auto c : toJuce(characters)) input->key(juce::KeyPress(static_cast<int>(juce::CharacterFunctions::toUpperCase(c)), {}, c));
}

MenuItem item(std::string text, std::function<void()> action, std::vector<MenuItem> submenu) {
    MenuItem m;
    m.text = std::move(text);
    m.action = std::move(action);
    m.submenu = std::move(submenu);
    return m;
}

}  // namespace bitlody::testing
